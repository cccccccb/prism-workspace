#pragma once
#include "prism/animation/motion_adapter.hpp"
#include "prism/animation/timeline.hpp"
#include "prism/contracts/panel_contour.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include "prism/runtime/presentation.hpp"
#include "prism/runtime/scene.hpp"
#include "prism/runtime/subtree_paint.hpp"
#include "prism/runtime/text_buffer.hpp"
#include "scene_node_layout_p.hpp"
#include "scene_node_properties_p.hpp"
#include "scene_node_records_p.hpp"
#include "scene_node_topology_p.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace prism::runtime {
struct PreparedFlipStart;
struct TextTransitionData;

// Authored metadata is frozen when a node is constructed. Region candidates
// share it; runtime values and theme-resolved state remain separate.
struct NodeDescriptor {
    std::vector<PropertyBinding> bindings;
    std::vector<TransitionSpec> transitions;
    std::string layout_motion;
    std::vector<StateRule> state_rules;
    LifecyclePose enter_pose;
    LifecyclePose exit_pose;
    std::vector<ReactiveBehaviorSpec> behaviors;
    PropertyMask allowed_properties{PropertyMask::All()};
    std::uint64_t source_key{0};
    std::uint64_t shared_key{0};
    std::shared_ptr<const NodePropertyContract> property_contract;
    std::shared_ptr<const ComponentModelContract> model_contract;
    std::shared_ptr<const ComponentTrace> component_trace;
    std::optional<ComponentNodeOrigin> origin;
};

struct Scene::NodeValues {
    std::shared_ptr<const NodeDescriptor> descriptor;
    Kind kind{Kind::Card};
    std::string region;
    bool region_mounted{false};
    std::optional<bool> presentation_scope_override;
    bool cache_boundary{false};
    std::optional<GestureSpec> gesture;
    std::shared_ptr<const std::vector<StateRule>> resolved_state_rules;
    VisualPresentation presentation{};
    Style style{};
    std::shared_ptr<const contracts::Contour> contour_source;
    std::shared_ptr<const contracts::Contour> contour;
    std::optional<AttachedPanelRecipe> contour_recipe;
    std::optional<contracts::PanelContourSpec> contour_spec;
    std::optional<contracts::PanelContourRequest> contour_request;
    std::shared_ptr<const contracts::Contour> contour_prepared;
    std::optional<PopupPlacement> popup_placement;
    NodeProperties authored;
    std::vector<GradientTemplateRef> gradient_templates;
    std::string text;
    std::string placeholder;
    std::string action;
    EventBindings events;
    std::string icon;
    std::string stream_id;
    std::string surface_anchor;
    double value{0};
    NumberDomain number_domain;
    SliderPart slider_part{SliderPart::None};
    std::string popup_for;
    std::string tooltip_for;
    double tooltip_delay_ms{500};
    ScrollPart scroll_part{ScrollPart::None};
    double scroll_speed{3};
    bool checked{false};
    std::string selected_key;
    std::string option_key;
    contracts::ResourceId image{};
    contracts::LogicalSize intrinsic_size{};
    bool image_ready{false};
    bool enabled{true};
};

// Owner-local input state is deliberately excluded from shared node content.
// Candidates receive an explicit visual projection; sessions and hit cells stay
// with their owner. Unchanged text preserves the live selection and history.
struct NodeRuntimeState {
    std::uint64_t popup_token{};
    contracts::NodeId popup_anchor;
    std::optional<contracts::LogicalRect> popup_anchor_rect;
    TextBuffer editor;
    // Derived immutable memo, local to this node view. No callback or owner
    // pointer is retained; it is never part of the published interaction state.
    mutable std::shared_ptr<const PreparedTextLayout> text_preparation;
    std::vector<std::pair<std::size_t, contracts::LogicalRect>> text_cells;
    std::uint64_t control_revision{};
    std::uint64_t remount_key{0};
    InteractionState interaction{};
    std::unique_ptr<ControlValueSession> control_session;
};

struct Scene::Node {
    contracts::NodeId id{};
    std::uint64_t revision{1};
    std::vector<PropertyAssignment> state_values;
    bool decorative{};

    Node(contracts::NodeId identity, NodeRecords &records) : id(identity), records_(&records)
    {
        assert(records_->Find(id));
    }

    Node Project(NodeRecords &records) const;

    // Short-lived edit references must not cross a table fork or publication.
    const NodeValues &Content() const noexcept
    {
        const auto *record = records_->Find(id);
        assert(record);
        return *record;
    }

    NodeValues &EditContent()
    {
        return records_->Edit(id);
    }

    void PrepareContentWrite()
    {
        records_->Reserve(id);
    }

    void SwapContent(Node &other) noexcept
    {
        records_->SwapPrepared(id, *other.records_, other.id);
    }

    void RebindRecords(NodeRecords &records) noexcept
    {
        assert(records.Find(id));
        records_ = &records;
    }

private:
    NodeRecords *records_;

public:
    NodeRuntimeState runtime;
    NodeLayoutState layout;
    NodeTopology topology;
    contracts::NodeId state_owner;
};

// Candidate-local read projections use stable paged storage. They never borrow
// source nodes and remain alive after promotion, so short-lived read references
// are not invalidated by a write. New reads always resolve through Scene::Find.
struct Scene::NodeViews {
    static constexpr std::size_t PageSize = NodeRecords::PageSize;
    using Page = std::array<std::optional<Node>, PageSize>;
    std::vector<std::unique_ptr<Page>> pages;

    const Node *Add(Node node)
    {
        const auto index = node.id.index / PageSize;
        if (pages.size() <= index) {
            pages.resize(index + 1);
        }
        if (!pages[index]) {
            pages[index] = std::make_unique<Page>();
        }
        auto &slot = (*pages[index])[node.id.index % PageSize];
        if (slot) {
            throw std::logic_error("Duplicate node view identity");
        }
        return &slot.emplace(std::move(node));
    }

    const Node *Find(contracts::NodeId id) const noexcept
    {
        const auto index = id.index / PageSize;
        if (!id || index >= pages.size() || !pages[index]) {
            return nullptr;
        }
        const auto &slot = (*pages[index])[id.index % PageSize];
        return slot && slot->id == id ? &*slot : nullptr;
    }
};

// Short-lived ranges borrow topology IDs and an explicit resolution context.
// They neither own a frozen scene nor extend the lifetime of the node table.
template <typename NodeType> struct Scene::NodeRange {
    using Owner = std::conditional_t<std::is_const_v<NodeType>, const Scene, Scene>;

    struct Iterator {
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = NodeType *;
        using difference_type = std::ptrdiff_t;
        using pointer = NodeType **;
        using reference = NodeType *;
        Owner *scene{};
        std::vector<contracts::NodeId>::const_iterator position;

        NodeType *operator*() const
        {
            if constexpr (std::is_const_v<NodeType>) {
                return scene->Find(*position);
            } else {
                return scene->EditNode(*position);
            }
        }

        Iterator &operator++()
        {
            ++position;
            return *this;
        }

        Iterator operator++(int)
        {
            auto old = *this;
            ++*this;
            return old;
        }

        Iterator &operator--()
        {
            --position;
            return *this;
        }

        Iterator operator--(int)
        {
            auto old = *this;
            --*this;
            return old;
        }

        bool operator==(const Iterator &) const = default;
    };

    Owner *scene;
    const std::vector<contracts::NodeId> &ids;

    Iterator begin() const
    {
        return {scene, ids.begin()};
    }

    Iterator end() const
    {
        return {scene, ids.end()};
    }

    auto rbegin() const
    {
        return std::make_reverse_iterator(end());
    }

    auto rend() const
    {
        return std::make_reverse_iterator(begin());
    }

    std::size_t size() const
    {
        return ids.size();
    }

    bool empty() const
    {
        return ids.empty();
    }

    NodeType *operator[](std::size_t index) const
    {
        return *Iterator{scene, ids.begin() + index};
    }

    NodeType *front() const
    {
        return (*this)[0];
    }

    NodeType *back() const
    {
        return (*this)[ids.size() - 1];
    }
};

struct Scene::InputState {
    struct Pointer {
        contracts::InputSource source{};
        contracts::NodeId hovered{}, captured{};
        std::string action;
        contracts::LogicalPoint position{};
        bool inside{};
        std::shared_ptr<const InputSnapshot> snapshot;
        bool submitted{};
        std::uint64_t gesture{};
        std::uint64_t control_revision{};
    };

    struct Focus {
        std::uint64_t seat{};
        contracts::NodeId node{};
        bool visible{};
    };

    struct KeyPress {
        contracts::InputSource source{};
        contracts::NodeId node{};
        std::uint32_t key{};
        std::string action;
        std::uint64_t control_revision{};
    };

    struct Touch {
        contracts::InputSource source{};
        contracts::InputContactId contact{};
        contracts::NodeId captured{};
        std::string action;
        contracts::LogicalPoint position{};
        bool inside{};
        std::shared_ptr<const InputSnapshot> snapshot;
        bool submitted{};
        std::uint64_t gesture{};
    };

    struct Gesture {
        contracts::GestureEvent event;
        GestureSpec spec;
        std::string click_action;
        bool dragging{};
        bool begin_pending{};
        contracts::LogicalPoint begin_position{};
        std::uint64_t begin_time_ns{};
        bool update_pending{};
        std::uint64_t update_time_ns{};
        std::optional<contracts::GesturePhase> terminal;
    };

    struct SliderStream {
        contracts::NodeId node;
        std::string action;
        EventBinding change_event;
        EventBinding commit_event;
        contracts::InputSource source;
        std::uint32_t key{}; // Zero is a pointer stream.
        contracts::LogicalRect track;
        std::uint64_t interaction{};
        std::uint64_t revision{};
        NumberDomain domain;
        ControlValueSession session{NumberDomain{}, 0.0};
        bool preview_pending{};
        std::optional<ControlValueEvent> terminal;
    };

    std::vector<SliderStream> sliders;
    std::uint64_t slider_sequence{};
    std::string clipboard;
    std::vector<Gesture> gestures;
    std::vector<Pointer> pointers;
    std::vector<Focus> focus;
    std::vector<KeyPress> keys;
    std::vector<Touch> touches;
    // Only active targets are revisited for pointer motion; idle nodes need no scan.
    std::vector<contracts::NodeId> active;
    EventBinding active_hover_enter;
    EventBinding active_hover_leave;
};

struct Scene::PopupSurfaceAdoption {
    PopupSurfaceIdentity identity;
    PopupSurfacePlan plan;
    std::shared_ptr<const InputSnapshot> trusted_input;
    std::map<std::uint32_t, double> scroll_offsets;
};

struct Scene::OwnerModalState {
    contracts::NodeId root;
    contracts::NodeId return_region;
    std::uint64_t token{}, surface_token{}, seat{};
    bool input_ready{true};
    std::vector<InputState::Focus> focus;
};

struct Scene::TooltipState {
    struct Candidate {
        contracts::NodeId tooltip, anchor;
        contracts::InputSource source;
        bool keyboard{};
        bool operator==(const Candidate &) const = default;
    };

    Candidate candidate, blocked;
    contracts::LogicalRect candidate_bounds{};
    double candidate_delay_ms{};
    std::optional<std::uint64_t> deadline;
    std::uint64_t last_now{};
    bool owner_available{true};
    bool prefer_keyboard{};
    bool mutating{};
};

struct Scene::AnimationState {
    using Key = std::pair<std::uint32_t, DslProperty>;

    struct Track {
        Track(const animation::AnimationClock &clock, contracts::NodeId node_id,
              DslProperty property_id, PropertyValue from_value, PropertyValue target_value)
            : node(node_id), property(property_id),
              value_space(std::holds_alternative<double>(from_value) &&
                          std::holds_alternative<double>(target_value)),
              from(std::move(from_value)), target(std::move(target_value)), presented(from),
              progress(clock)
        {
        }

        contracts::NodeId node;
        DslProperty property;
        bool value_space{false};
        PropertyValue from;
        PropertyValue target;
        PropertyValue presented;
        animation::ScalarTimeline progress;

        PropertyValue Evaluate(const animation::MotionSample &sample) const;
    };

    struct TextTransition {
        TextTransition(const animation::AnimationClock &clock, contracts::NodeId node_id,
                       std::shared_ptr<const TextTransitionData> payload)
            : node(node_id), data(std::move(payload)), progress(clock)
        {
        }

        contracts::NodeId node;
        std::shared_ptr<const TextTransitionData> data;
        double presented_progress{0.0};
        animation::ScalarTimeline progress;
    };

    struct ExitGhost {
        struct Channel {
            DslProperty property{DslProperty::Opacity};
            animation::ScalarTimeline timeline;
            bool active{false};
            double value{0.0};
            double velocity{0.0};
            double target{0.0};

            Channel(const animation::AnimationClock &clock, DslProperty prop, double initial)
                : property(prop), timeline(clock), value(initial), target(initial)
            {
            }

            bool Start(double from, double dst, double initial_velocity,
                       const animation::MotionSpec &motion, std::uint64_t now);
            bool Advance(std::uint64_t now, bool &any_running);
            void UpdateDeadline(std::uint64_t now, std::uint64_t &next) const;
        };

        std::uint64_t source_key{0};
        SubtreePaint paint;
        VisualPresentation current{};
        std::vector<std::unique_ptr<Channel>> channels;
        std::vector<contracts::ResourceId> image_ids;

        bool Advance(std::uint64_t now, bool &changed);
        void UpdateDeadline(std::uint64_t now, std::uint64_t &next) const;
        const Channel *FindChannel(DslProperty prop) const noexcept;
    };

    struct LiveScalarSample {
        double value{0.0};
        double velocity{0.0};
        bool has_track{false};
    };

    explicit AnimationState(const animation::AnimationClock &value) : clock(value)
    {
    }

    static std::uint64_t LifecycleIdentity(const Node &node) noexcept;
    static std::uint64_t CombineLifecycleKey(std::uint64_t source_key,
                                             std::uint64_t remount_key) noexcept;
    static LiveScalarSample SampleNodeScalar(const Node &node, const AnimationState *anim,
                                             DslProperty prop, std::uint64_t now);
    static bool HasExitingAncestor(const Scene &source, const Node &node,
                                   const std::unordered_map<std::uint64_t, Node *> *surviving_keys,
                                   const std::vector<const Node *> *removed_set);
    void StartSingleEnterTrack(const std::optional<contracts::ThemeSnapshot> &theme, Node &node,
                               const LifecyclePose &enter, DslProperty prop, double from_val,
                               double initial_velocity, double target_val, std::uint64_t now);
    bool StartEnterTracksForNode(const std::optional<contracts::ThemeSnapshot> &theme, Node &node,
                                 const ExitGhost *interrupted, std::uint64_t now);
    static std::unique_ptr<ExitGhost>
    CreateExitGhost(const Node &node, const AnimationState *source_anim,
                    const animation::AnimationClock &clock,
                    const std::optional<contracts::ThemeSnapshot> &theme, std::uint64_t source_key,
                    const RenderTree &render_tree, contracts::ResourceId font, std::uint64_t now);
    bool CaptureRemountExitGhost(const Scene &scene, const Node &node,
                                 std::uint64_t old_lifecycle_key, std::uint64_t now);
    bool SpawnRemountEnterTracks(const std::optional<contracts::ThemeSnapshot> &theme, Node &node,
                                 std::uint64_t new_lifecycle_key, std::uint64_t now);
    bool StartTextTransition(const std::optional<contracts::ThemeSnapshot> &theme, Node &node,
                             std::string old_text, std::shared_ptr<const ShapedText> old_shaped,
                             bool shape_was_dirty, std::uint64_t now);

    using ReactiveKey = std::pair<std::uint32_t, std::uint32_t>;

    struct ReactiveNodeOverride {
        static constexpr std::uint8_t kMaxProps = 8U;
        std::optional<double> axis_layout_scale;
        std::array<std::pair<DslProperty, double>, kMaxProps> props{};
        std::uint8_t prop_count{0};

        bool SameAs(const ReactiveNodeOverride &other) const noexcept;
        bool AffectsLayout() const noexcept;
        void WriteProp(const ReactivePropTarget &target, double raw_value) noexcept;
        void MergeFrom(const ReactiveNodeOverride &src) noexcept;
    };

    struct ReactiveChannelRuntime {
        explicit ReactiveChannelRuntime(const animation::AnimationClock &clock) : timeline(clock)
        {
        }

        animation::ScalarTimeline timeline;
        double presented{0.0};
        double target{0.0};
        bool initialized{false};
        bool prev_snap_high{false};
    };

    struct ReactiveBehaviorRuntime {
        ReactiveBehaviorRuntime(const animation::AnimationClock &clock, contracts::NodeId id,
                                std::size_t index, std::size_t initial_channels)
            : owner(id), behavior_index(index)
        {
            channels.reserve(initial_channels);
            for (std::size_t i = 0; i < initial_channels; ++i) {
                channels.emplace_back(clock);
            }
        }

        contracts::NodeId owner;
        std::size_t behavior_index{0};
        bool pointer_engaged{false};
        bool has_last_rest{false};
        double last_rest_main{0.0};
        double last_rest_cross{0.0};
        std::vector<ReactiveChannelRuntime> channels;
        std::vector<bool> prev_watch_states;
        std::unordered_map<std::uint32_t, ReactiveNodeOverride> node_overrides;

        bool HasRunningChannels() const noexcept
        {
            for (const auto &ch : channels) {
                if (ch.timeline.State() == animation::MotionState::Running) {
                    return true;
                }
            }
            return false;
        }
    };

    static void BumpReactiveOverrideRevisions(
        Scene &scene, const std::unordered_map<std::uint32_t, ReactiveNodeOverride> &map);
    static SignalFrame BuildNodeSignalFrame(const Scene &scene, const Node &node,
                                            const ReactiveBehaviorSpec *behavior_hint,
                                            bool engaged_hint);
    bool EvaluateReactiveBehaviorInstance(Scene &scene, const Node &owner,
                                          const ReactiveBehaviorSpec &spec,
                                          ReactiveBehaviorRuntime &rt, std::uint64_t now,
                                          bool sync_targets, bool &out_layout_changed);
    bool SyncReactiveBehaviors(Scene &scene, std::uint64_t now);
    bool AdvanceReactiveBehaviors(Scene &scene, std::uint64_t now, bool &out_layout_changed);
    bool HasRunningReactiveBehaviors() const noexcept;
    void UpdateReactiveDeadlines(std::uint64_t now, std::uint64_t &next) const noexcept;
    void ApplyReactiveOverrides(const Node &node, SnapshotNode &snapshot) const noexcept;
    bool ClearReactiveBehaviors(Scene &scene) noexcept;
    bool DropReactiveNodes(Scene &scene, const std::vector<const Node *> &nodes) noexcept;
    bool AdoptReactiveBehaviorsFrom(Scene &scene, const Node &next_node, const Node &prev_node,
                                    AnimationState &prev_anim, std::uint64_t now,
                                    bool &out_layout_changed);
    void RebuildReactiveOverridesMap();
    void DrainWatchEvents(std::vector<EventBinding> &out) noexcept;

    struct FlipOrigin {
        contracts::LogicalRect visual_rect{};
        double vx{0.0};
        double vy{0.0};
        double vw{0.0};
        double vh{0.0};
    };

    struct FlipTrack {
        FlipTrack(const animation::AnimationClock &clock, contracts::NodeId node_id)
            : node(node_id), tx(clock), ty(clock), tw(clock), th(clock)
        {
        }

        contracts::NodeId node;
        contracts::LogicalRect target_bounds{};
        bool box_morph{false};
        bool has_backdrop{false};
        double dx{0.0};
        double dy{0.0};
        double dw{0.0};
        double dh{0.0};
        double vx{0.0};
        double vy{0.0};
        double vw{0.0};
        double vh{0.0};
        animation::ScalarTimeline tx;
        animation::ScalarTimeline ty;
        animation::ScalarTimeline tw;
        animation::ScalarTimeline th;

        bool Running() const noexcept;
        bool Advance(std::uint64_t now, bool &out_changed);
        void UpdateDeadline(std::uint64_t now, std::uint64_t &next) const noexcept;
        void SampleLive(std::uint64_t now, double &out_dx, double &out_dy, double &out_dw,
                        double &out_dh, double &out_vx, double &out_vy, double &out_vw,
                        double &out_vh) noexcept;
    };

    static bool SubtreeHasBackdrop(const Scene &scene, const Node &node) noexcept;
    static bool ReadFlipTrackState(const Node &target, AnimationState *live_anim,
                                   const AnimationState *const_anim, std::uint64_t now, double &dx,
                                   double &dy, double &dw, double &dh, double &vx, double &vy,
                                   double &vw, double &vh, bool &is_morph) noexcept;
    static FlipOrigin ComputeWorldVisualOrigin(const Scene &scene, const Node &node,
                                               AnimationState *live_anim,
                                               const AnimationState *const_anim,
                                               std::uint64_t now) noexcept;
    void RecordRegionFlipNode(const Scene &source, const Node *node, std::uint64_t now,
                              std::unordered_map<std::uint64_t, std::uint32_t> &key_occ);
    void CaptureFlipOrigins(const Scene &source, std::uint64_t now);
    void CaptureRegionFlipOrigins(const Scene &source, const std::vector<const Node *> &removed,
                                  const std::vector<std::pair<Node *, Node *>> &pairs,
                                  std::uint64_t now);
    void PrepareFlips(const Scene &scene, SceneSnapshot &snapshot, bool layout_changed,
                      std::vector<PreparedFlipStart> &out, bool &out_composite) const;
    void CommitPreparedFlips(Scene &scene, const std::vector<PreparedFlipStart> &prepared,
                             bool layout_changed, std::uint64_t now);
    bool AdvanceFlipTracks(Scene &scene, std::uint64_t now, bool &out_composite);
    void UpdateFlipDeadlines(std::uint64_t now, std::uint64_t &next) const noexcept;
    void ApplyFlipToRegionShape(const Scene &scene, const Node &node,
                                contracts::LogicalRect &bounds) const noexcept;
    bool ClearFlipTracks(Scene &scene) noexcept;
    bool DropFlipNodes(Scene &scene, const std::vector<const Node *> &nodes) noexcept;
    void CancelHiddenFlipTracks(const Scene &scene) noexcept;
    void OnViewportResized(Scene &scene) noexcept;
    static bool HasSharedKeyInSet(const Scene &scene, const Node &node,
                                  const std::unordered_set<std::uint64_t> &keys) noexcept;

    const animation::AnimationClock &clock;
    std::map<Key, std::unique_ptr<Track>> tracks;
    std::map<std::uint32_t, std::unique_ptr<TextTransition>> text_transitions;
    std::vector<std::unique_ptr<ExitGhost>> exit_ghosts;
    std::map<ReactiveKey, std::unique_ptr<ReactiveBehaviorRuntime>> reactive_behaviors;
    std::unordered_map<std::uint32_t, ReactiveNodeOverride> reactive_overrides;
    std::vector<EventBinding> pending_watch_events;
    std::unordered_map<std::uint32_t, std::unique_ptr<FlipTrack>> flip_tracks;
    std::unordered_map<std::uint64_t, FlipOrigin> pending_shared_flips;
    std::unordered_map<std::uint64_t, FlipOrigin> pending_keyed_flips;
    bool suppress_next_flip{false};
};

namespace scene_detail {
inline constexpr std::uint64_t kFallbackSampleNs = 8'000'000;

inline std::uint64_t AddSaturated(std::uint64_t start, std::uint64_t offset) noexcept
{
    return start > std::numeric_limits<std::uint64_t>::max() - offset
               ? std::numeric_limits<std::uint64_t>::max()
               : start + offset;
}

inline void AccumulateDeadline(const animation::ScalarTimeline &timeline, std::uint64_t now,
                               std::uint64_t &next) noexcept
{
    const auto end = timeline.CompletionDeadlineNs();
    const auto fallback = AddSaturated(now, kFallbackSampleNs);
    const auto candidate = end ? std::min(*end, fallback) : fallback;
    next = std::min(next, candidate);
}

inline double ClampScalarProperty(DslProperty property, double value) noexcept
{
    const auto &meta = ui::MetaOf(property);
    return std::clamp(value, meta.min_value, meta.max_value);
}

inline const TransitionSpec *FindTransitionSpec(const std::vector<TransitionSpec> &transitions,
                                                DslProperty property) noexcept
{
    const auto found = std::find_if(
        transitions.begin(), transitions.end(),
        [property](const TransitionSpec &transition) { return transition.property == property; });
    return found == transitions.end() ? nullptr : &*found;
}

inline animation::MotionSpec
ResolveThemeMotion(const std::optional<contracts::ThemeSnapshot> &theme,
                   std::string_view motion_name) noexcept
{
    if (!theme || contracts::IsReducedMotion(theme->motion) || motion_name.empty()) {
        return animation::MotionSpec{};
    }
    if (const auto *entry = contracts::FindMotion(theme->motion, motion_name)) {
        return animation::ToMotionSpec(*entry);
    }
    return animation::MotionSpec{};
}

inline animation::MotionSpec
ResolveTransitionMotion(const std::optional<contracts::ThemeSnapshot> &theme,
                        const TransitionSpec &spec) noexcept
{
    if (theme && contracts::IsReducedMotion(theme->motion)) {
        return animation::MotionSpec{};
    }
    if (!spec.motion.empty()) {
        return ResolveThemeMotion(theme, spec.motion);
    }
    if (spec.duration_ms > 0) {
        return animation::MotionSpec::FromDuration(
            {static_cast<std::uint64_t>(spec.duration_ms) * 1'000'000ULL, 0, spec.easing, {}});
    }
    return animation::MotionSpec{};
}

inline bool Inside(contracts::LogicalRect r, contracts::LogicalPoint p)
{
    return p.x >= r.x && p.y >= r.y && p.x < r.x + r.width && p.y < r.y + r.height;
}

inline bool ValidSize(contracts::LogicalSize s)
{
    return std::isfinite(s.width) && std::isfinite(s.height) && s.width > 0 && s.height > 0 &&
           s.width <= 16384 && s.height <= 16384;
}

inline bool ValidEditorText(Kind kind, const PropertyValue &value)
{
    if (kind != Kind::TextField && kind != Kind::TextArea) {
        return true;
    }
    const auto *text = std::get_if<std::string>(&value);
    return text && TextBuffer::Valid(*text) &&
           (kind != Kind::TextField || text->find_first_of("\r\n") == std::string::npos);
}

inline bool ValidPropertyValue(DslProperty id, const PropertyValue &value)
{
    return ::prism::runtime::ValidPropertyValue(id, value);
}

} // namespace scene_detail
} // namespace prism::runtime
