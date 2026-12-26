#pragma once
#include "prism/contracts/display_list.hpp"
#include "prism/contracts/events.hpp"
#include "prism/contracts/font.hpp"
#include "prism/contracts/gesture.hpp"
#include "prism/contracts/surface_anchor.hpp"
#include "prism/contracts/surface_effect.hpp"
#include "prism/contracts/theme.hpp"
#include "prism/runtime/animation_sample.hpp"
#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/control_value.hpp"
#include "prism/runtime/frame_build.hpp"
#include "prism/runtime/input_snapshot.hpp"
#include "prism/runtime/owner_modal.hpp"
#include "prism/runtime/popup.hpp"
#include "prism/runtime/popup_surface.hpp"
#include "prism/runtime/text_layout.hpp"
#include "prism/runtime/ui_install.hpp"
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::animation {
class AnimationClock;
}

namespace prism::runtime {
struct PreparedTextLayout;
template <typename Record> class NodeRecordTable;
struct RenderTree;
class PaintBuilderState;
struct SnapshotNode;
struct SceneSnapshot;
struct SceneRegionShape;
struct SceneRegionPlacement;
struct PropertyDescriptor;

enum class OverflowMode : std::uint8_t { Visible, Clip };
enum class InputShapeMode : std::uint8_t { Visible, Bounds };
enum class ScrollPart : std::uint8_t { None, Track, Thumb };
enum class SliderPart : std::uint8_t { None, Track, Fill, Thumb };

struct Style {
    bool visible{true};
    double min_viewport_width{}, max_viewport_width{};
    double min_viewport_height{}, max_viewport_height{};

    bool FitsViewport(contracts::LogicalSize size) const
    {
        return size.width >= min_viewport_width && size.height >= min_viewport_height &&
               (max_viewport_width == 0 || size.width < max_viewport_width) &&
               (max_viewport_height == 0 || size.height < max_viewport_height);
    }

    double width{0};  // automatic: intrinsic leaves, remaining-space containers
    double height{0}; // automatic; Card fills containers and measures text
    bool fit_width{false}, fit_height{false};
    double min_width{0}, max_width{0}, min_height{0}, max_height{0};
    std::optional<double> x;
    std::optional<double> y;
    double padding{0};
    double spacing{0};
    double radius{0};
    contracts::Color background{0, 0, 0, 0};
    std::optional<contracts::Gradient> background_gradient;
    contracts::Color foreground{255, 255, 255, 255};
    std::optional<contracts::Color> placeholder_color;
    double font_size{16};
    double line_height{0}; // 0 keeps the component default; positive values set a minimum.
    std::string font_family;
    contracts::FontWeight font_weight{contracts::FontWeight::Regular};
    contracts::FontSlant font_style{contracts::FontSlant::Normal};
    double letter_spacing{0.0};
    contracts::TextAlign text_align{contracts::TextAlign::Start};
    contracts::TextWrap text_wrap{contracts::TextWrap::None};
    contracts::TextMotion text_motion{contracts::TextMotion::None};
    double max_lines{0.0};
    bool ellipsis{false};
    bool clip{false};
    ui::Align align{ui::Align::Stretch};
    ui::Justify justify{ui::Justify::Start};
    ui::Anchor anchor{ui::Anchor::Fill};
    OverflowMode overflow{OverflowMode::Visible};
    double flex{0};
    double inset{0};
    double padding_x{-1}, padding_y{-1};
    double columns{0};
    double row_height{0};
    double border_width{0};
    contracts::Color border_color{255, 255, 255, 0};
    std::optional<contracts::Gradient> border_gradient;
    std::vector<contracts::ShadowSpec> shadows;
    double default_inner_shadow_y{1.0};
    double backdrop_blur{0};
    contracts::ImageFit image_fit{contracts::ImageFit::Fill};
    std::string material;
    InputShapeMode input_shape{InputShapeMode::Visible};
    ui::PopupPlacement popup_placement{ui::PopupPlacement::Auto};
    ui::PopupAnchorAlign popup_anchor_align{ui::PopupAnchorAlign::Start};
    double popup_gap{6.0};
    ui::PopupArrow popup_arrow{ui::PopupArrow::None};
    ui::DismissPolicy dismiss_policy{ui::DismissPolicy::LightDismiss};
    ui::OverlayBackdrop overlay_backdrop{ui::OverlayBackdrop::None};

    enum class ShadowField : std::uint8_t { Blur, OffsetX, OffsetY, Spread, StyleMode, Color };

    const contracts::ShadowSpec *FindPrimaryShadow(bool inset) const noexcept;
    contracts::ShadowSpec *FindPrimaryShadow(bool inset) noexcept;
    contracts::ShadowSpec &EnsurePrimaryShadow(bool inset);
    void WriteShadowField(bool inset, ShadowField field, const PropertyValue &value);
    PropertyValue ReadShadowField(bool inset, ShadowField field) const;

    bool ClipsContent() const noexcept
    {
        return clip || overflow == OverflowMode::Clip;
    }

    double ClampWidth(double value) const noexcept
    {
        if (min_width > 0.0) {
            value = std::max(value, min_width);
        }
        if (max_width > 0.0) {
            value = std::min(value, max_width);
        }
        return value;
    }

    double ClampHeight(double value) const noexcept
    {
        if (min_height > 0.0) {
            value = std::max(value, min_height);
        }
        if (max_height > 0.0) {
            value = std::min(value, max_height);
        }
        return value;
    }

    contracts::FontSpec BuildFontSpec() const
    {
        return {font_family, font_weight,    font_style,
                font_size,   letter_spacing, text_motion == contracts::TextMotion::NumericRoll};
    }

    contracts::ParagraphStyle BuildParagraphStyle(double max_width = 0.0) const noexcept
    {
        const std::uint32_t clamped_lines = (max_lines >= 1.0 && std::isfinite(max_lines))
                                                ? static_cast<std::uint32_t>(std::lround(max_lines))
                                                : 0U;
        return {max_width, line_height, text_align, text_wrap, clamped_lines, ellipsis};
    }

    bool NeedsWidthReflow() const noexcept
    {
        return text_wrap != contracts::TextWrap::None || ellipsis ||
               text_align != contracts::TextAlign::Start;
    }
};

// Per-scene work; isolated theme validation candidates have their own counters.
struct SceneRenderStats {
    std::uint64_t build_calls{}, builds{}, layouts{};
    bool operator==(const SceneRenderStats &) const = default;
};

// Identities are local to this Scene; the SDK owns the enclosing UI load identity.
struct HitResult {
    contracts::NodeId node{};
    contracts::LogicalPoint localPosition{};
};

struct InteractionState {
    bool hovered{}, pressed{}, captured{}, focused{}, focusVisible{}, dragging{};
    bool enabled{true};
    bool selected{};
    bool operator==(const InteractionState &) const = default;
};

struct ScrollMetrics {
    double offset{}, maximum{}, viewport_height{}, content_height{};
};

struct TextLayoutInfo {
    double width{}, height{}, font_size{};
};

struct Activation {
    contracts::NodeId node{};
    std::string action;
    EventBinding event{};
};

struct TextEdit {
    std::string action;
    std::string text;
    EventBinding event{};
};

struct InteractionResult {
    std::optional<ControlEdit> control_edit;
    std::optional<TextEdit> text_edit;
    bool changed{};
    std::optional<Activation> activation;
    std::optional<EventBinding> hover_enter;
    std::optional<EventBinding> hover_leave;
    std::vector<EventBinding> watch_events;
};

class SceneConstruction;
class PreparedRegionTransaction;
class Scene;

class Scene {
public:
    explicit Scene(Blueprint root, ShapeText shaper, contracts::ResourceId font = {},
                   std::optional<contracts::ThemeSnapshot> theme = {},
                   BindingValues initial_models = {});
    ~Scene();
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;
    bool SetSlot(std::string_view name, std::string value);
    ValueCancelReason ControlEditInvalidation(const ControlEdit &edit) const;
    std::vector<ControlEdit> TakeControlEvents();
    bool IsCurrentControlEdit(const ControlEdit &edit) const;
    bool AcceptsBinding(std::string_view name, const PropertyValue &value) const;
    bool SetBinding(std::string_view name, PropertyValue value);
    bool SetProperty(contracts::NodeId id, DslProperty property, PropertyValue value);
    // Enable transitions only after the initial Prepared UI has been installed.
    // A supplied clock must outlive this Scene.
    void EnableAnimations(const animation::AnimationClock *clock = nullptr);
    void AdoptTransitionsFrom(Scene &previous);
    void CollectExitGhostImages(std::set<std::uint64_t> &out) const;
    bool HasActiveAnimations() const noexcept;
    std::uint64_t AnimationNowNs() const noexcept;
    const animation::AnimationClock &AnimationClockSource() const noexcept;
    bool AdvanceAnimations(std::uint64_t now);
    std::vector<EventBinding> TakeWatchEvents();
    // Resolves local input state without changing authored bindings or theme references.
    void ResolveInteractionStyles();
    std::optional<std::uint64_t> NextAnimationDeadlineNs(std::uint64_t now) const noexcept;

    // Passive owner-local explanation; never changes focus or input scope.
    bool ReconcileTooltip(std::uint64_t now);
    std::optional<std::uint64_t> NextTooltipDeadlineNs() const noexcept;
    bool HideTooltip(bool suppress_current = false) noexcept;

    contracts::NodeId TooltipNode() const noexcept
    {
        return active_tooltip_;
    }

    contracts::NodeId TooltipAnchor() const noexcept
    {
        return tooltip_anchor_;
    }

    AnimationSampleStamp AnimationSample() const noexcept
    {
        return animation_sample_;
    }

    // Validates a detached candidate before changing the retained scene.
    bool ApplyTheme(const contracts::ThemeSnapshot &, std::string *diagnostic = nullptr);

    // Throwaway candidates only: avoids duplicating budgeted node construction.
    // A failed candidate may be mutated and must not be installed.
    bool PrepareDetached(const BindingValues &, std::string *diagnostic = nullptr);
    Blueprint RegionBlueprint(std::span<const RegionUpdate>) const;
    std::unique_ptr<PreparedRegionTransaction>
    PrepareRegions(std::span<const RegionUpdate>, const BindingValues &, bool replacement = false);
    // Frozen binding-only candidate: retains topology and NodeIds. Advance,
    // layout, validation and commit use the same transaction contract as regions.
    std::unique_ptr<PreparedRegionTransaction> PrepareBindings(const BindingValues &);
    bool IsCurrent(const PreparedRegionTransaction &) const noexcept;
    // Budget counts construction nodes, validation nodes and phase transitions.
    // Deadlines are checked between work units, not within a validator.
    bool AdvanceRegions(PreparedRegionTransaction &, std::size_t max_work,
                        std::chrono::steady_clock::time_point deadline);
    // Requires explicit completed validation with these bindings; never drains preparation.
    // Retains at most one consumed region batch. Work releases one node, page,
    // render node or index entry; final ancillary destruction is still synchronous.
    bool RetirementPending() const noexcept;
    std::size_t AdvanceRetirement(std::size_t max_work,
                                  std::chrono::steady_clock::time_point deadline);
    bool CommitRegions(PreparedRegionTransaction &, const BindingValues &,
                       std::string *diagnostic = nullptr);
    bool RegionMounted(std::string_view region) const;

    std::uint64_t TransactionRevision() const noexcept
    {
        return transaction_revision_;
    }

    contracts::NodeId RegionId(std::string_view region) const;

    std::uint64_t ThemeGeneration() const
    {
        return theme_ ? theme_->generation : 0;
    }

    bool SetViewport(contracts::LogicalSize size);
    contracts::LogicalSize MeasureContentSize(contracts::LogicalSize min_size,
                                              contracts::LogicalSize max_size) const;
    bool SetBackground(contracts::NodeId id, contracts::Color color);
    bool ApplyNodePatches(std::span<const NodePatch> patches);
    bool ImageReady(contracts::ResourceId image, contracts::LogicalSize intrinsic_size);
    std::optional<contracts::DisplayList> Build(contracts::WindowId window);
    std::optional<std::string> ActionAt(contracts::LogicalPoint point) const;
    std::optional<HitResult> HitTest(contracts::LogicalPoint point) const;
    std::optional<HitResult> HitTest(contracts::LogicalPoint point,
                                     const InputSnapshot &snapshot) const;
    // Geometry from the latest Build/Capture; the worker chooses when it becomes current.
    std::shared_ptr<const InputSnapshot> InputGeometry() const noexcept;
    // Freezes input-only changes after layout, without a display-list build attempt.
    std::shared_ptr<const InputSnapshot> CaptureInputSnapshot();
    // Complete resolved geometry for layout validation, including detached subtrees.
    // Its scene and version are zero; it grants no submitted input authority.
    std::shared_ptr<const InputSnapshot> CaptureLayoutGeometrySnapshot();
    // Called only after the worker confirms adopting this input geometry.
    bool ApplyInputSnapshot(const std::shared_ptr<const InputSnapshot> &snapshot);
    bool IsInputSnapshotAdopted(const InputSnapshot &snapshot) const noexcept;
    InteractionResult HandleInput(const contracts::WindowEvent &event);
    // A null snapshot has no submitted targets and cannot start an activation.
    InteractionResult HandleInput(const contracts::WindowEvent &event,
                                  const std::shared_ptr<const InputSnapshot> &snapshot);
    InteractionState State(contracts::NodeId id) const;
    bool HasFocusInRegion(std::string_view region) const;
    bool IsNodeInRegion(contracts::NodeId node, std::string_view region) const;
    // Same local enabled value as the Boolean DSL property; ancestors still constrain input.
    bool SetEnabled(contracts::NodeId id, bool enabled);
    bool CancelInput();
    // Restricts input to an existing subtree; presentation remains controlled by the DSL.
    std::optional<std::uint64_t> BeginOwnerModal(contracts::NodeId root, std::uint64_t seat = 0);
    // Retains the domain and text focus, revokes captures and all old projection input.
    std::optional<std::uint64_t> RefreshOwnerModal(std::uint64_t expected_token);
    // Blocks ordinary input without disabling the scope or its adopted geometry.
    bool SetOwnerModalInputReady(std::uint64_t expected_token, bool ready);
    // A geometric restoration barrier independent of the retired business modal.
    // The owner releases it only after adopting the restored endpoint or interrupting.
    void SetOwnerPresentationInputBlocked(bool blocked);
    bool OwnerPresentationInputBlocked() const noexcept;
    bool EndOwnerModal(std::uint64_t expected_token);
    std::uint64_t OwnerModalToken() const noexcept;
    std::uint64_t OwnerModalEpoch() const noexcept;
    std::vector<OwnerModalClosure> TakeOwnerModalClosures();
    // Drains owning values before callbacks can replace a UI or mutate the Scene.
    std::vector<contracts::GestureEvent> TakeGestureEvents();
    bool SetGesture(contracts::NodeId, std::optional<GestureSpec>);

    Dirty PendingDirty() const
    {
        return dirty_;
    }

    // Content invalidation is independent of display-list builds or surface
    // commits. A failed presentation can retry an already-built list.
    std::uint64_t PixelsRevision() const
    {
        return pixels_revision_;
    }

    void AcknowledgeComposite();

    std::uint64_t Generation() const
    {
        return generation_;
    }

    SceneRenderStats GetRenderStats() const
    {
        return {build_calls_, generation_, layout_count_};
    }

    contracts::NodeId RootId() const;
    contracts::LogicalRect Bounds(contracts::NodeId id) const;
    // A named Box containing a single Text supplies resolved layout and font metrics.
    std::optional<TextLayoutInfo> TextLayoutInRegion(std::string_view region) const;
    // Resolve measurement geometry, retaining paint. No input adoption or frame submission.
    void ResolveLayout();
    bool IsVisible(contracts::NodeId id) const;
    std::vector<contracts::SurfaceEffectRegion> SurfaceEffects() const;
    std::vector<contracts::SurfaceAnchorExport> SurfaceAnchors() const;
    const std::vector<contracts::SurfaceInputRegion> &InputRegions() const;
    // Convenience entry points use seat zero; platform dispatch goes through HandleInput.
    std::optional<ScrollMetrics> ScrollInfo(contracts::NodeId id) const;
    bool ScrollTo(contracts::NodeId id, double offset);
    bool OpenPopup(contracts::NodeId anchor, std::uint64_t seat = 0);
    bool ClosePopup(PopupCloseReason reason = PopupCloseReason::Escape);
    std::string ActivePopupFor() const;
    std::uint64_t ActivePopupAnchorKey() const;
    bool OpenPopupByFor(std::string_view popup_for, std::uint64_t seat = 0,
                        std::uint64_t preferred_anchor_key = 0);
    bool OpenPopupAt(std::string_view popup_for, contracts::LogicalPoint point,
                     std::uint64_t seat = 0);
    bool TogglePopupByFor(std::string_view popup_for, std::uint64_t seat = 0);

    struct FocusedTextState {
        std::string action;
        std::uint64_t seat{};
        bool visible{};
        std::size_t cursor{}, anchor{};
        double scroll_x{}, scroll_y{};
    };

    std::optional<FocusedTextState> FocusedTextSnapshot() const;
    bool RestoreFocusedText(const FocusedTextState &state);
    std::uint64_t PopupToken() const noexcept;
    std::uint64_t NativeSurfaceToken() const noexcept;
    contracts::NodeId NativeSurfaceRoot() const noexcept;
    std::optional<PopupSurfaceRequest>
    CapturePopupSurfaceRequest(std::uint64_t parent_configure_generation);
    std::optional<PopupSurfaceRequest>
    CapturePopupSurfaceRequest(std::uint64_t parent_configure_generation,
                               contracts::LogicalRect parent_window_geometry);
    std::optional<PopupSurfacePlan> PreparePopupSurface(const PopupSurfaceRequest &,
                                                        const PopupSurfaceConfigure &,
                                                        std::string *diagnostic = nullptr) const;
    // Returns accepted, including metadata-only adoption after the first pixel commit.
    // The Host validates UI/native submission credentials before calling this gate.
    bool AdoptPopupSurface(const PopupSurfacePlan &, const PopupSurfaceIdentity &);
    bool RevokePopupSurface(const PopupSurfaceIdentity &);
    bool HasPopupSurfaceAdoption() const noexcept;
    // Retains the successful native pixel lease across an input-epoch refresh.
    // It does not authorize input or adopt a new descriptor without submission.
    bool HasPopupSurfacePresentation() const noexcept;
    std::optional<PopupSurfaceIdentity> PopupSurfaceAdoptionIdentity() const noexcept;
    InteractionResult HandlePopupSurfaceInput(const contracts::WindowEvent &,
                                              const PopupSurfaceIdentity &,
                                              const std::shared_ptr<const InputSnapshot> &);
    PopupSurfacePreparationStats GetPopupSurfacePreparationStats() const noexcept;
    bool SetPointer(contracts::LogicalPoint point);
    bool FocusNext();
    std::optional<std::string> FocusedAction() const;
    void ReconcileForBuild();
    void BeginBuild(contracts::WindowId, FrameBuildOptions options = {});
    std::size_t AdvanceBuild(std::size_t, std::chrono::steady_clock::time_point);
    bool BuildReady() const noexcept;
    bool BuildStale() const noexcept;
    bool IsBuildCurrent() const noexcept;
    void CancelBuild() noexcept;
    FrameBuildPublication PublishBuild();

private:
    friend class SceneConstruction;
    friend class PreparedRegionTransaction;
    friend class FrameBuildWorkflow;
    friend class FrameBuildPublisher;
    friend class PopupSurfaceController;
    friend class SnapshotHitTester;
    friend class ProjectedStateAccumulator;
    friend class ProjectedInputEvaluator;
    friend class InputSnapshotWorkflow;
    friend class RootInputSnapshotWorkflow;
    struct NodeValues;
    using NodeRecords = NodeRecordTable<NodeValues>;
    struct Node;
    struct NodeViews;
    template <typename NodeType> struct NodeRange;
    enum class SnapshotMode { ForLayout, Resolved };
    SceneSnapshot CaptureSnapshot(SnapshotMode mode) const;
    void ApplyResolvedLayout(const SceneSnapshot &snapshot);
    void ApplyResolvedLayoutNode(const SnapshotNode &);
    SnapshotNode CaptureSnapshotNode(std::size_t, SnapshotMode) const;
    struct AnimationState;
    struct InputState;
    struct OwnerModalState;
    struct TooltipState;

    struct FrameBuildSourceIdentity;
    struct PreparedTextVisualUpdate;
    struct PreparedInputSnapshots;
    struct BuildPreparation;
    std::unique_ptr<BuildPreparation> build_preparation_;
    std::optional<contracts::DisplayList> TakeBuild();
    FrameBuildSourceIdentity CaptureBuildSourceIdentity() const noexcept;
    void ApplyPreparedInputSnapshots(PreparedInputSnapshots);

    struct EmptyConstruction {};

    Scene(EmptyConstruction, ShapeText, contracts::ResourceId,
          std::optional<contracts::ThemeSnapshot>);
    Node *AdoptNode(std::unique_ptr<Node>);
    Node *MakeNode(Blueprint blueprint, std::size_t depth = 1);
    Node *MakeShallowNode(Blueprint blueprint, std::size_t depth, contracts::NodeId identity = {});
    bool HasModel(std::string_view) const;
    bool AcceptsModel(std::string_view, const PropertyValue &) const;
    void InitializeNodeModels(Blueprint &);
    BindingValues MergedModels(const BindingValues &) const;
    BindingValues model_values_;
    std::map<std::string, std::vector<const ModelSlotContract *>, std::less<>> model_slots_;
    std::vector<std::shared_ptr<const ComponentModelContract>> model_contracts_;
    struct BindingProjection;
    bool AdvanceBindingProjection(BindingProjection &);
    void ProjectCandidateBindings(Scene &, const BindingValues &) const;
    void ValidateCandidate(Scene &, const BindingValues &) const;
    void ValidateCandidateGeometry(const Node &) const;

    void CopyResources(const Node &, Scene &, Node &) const;
    std::unique_ptr<PreparedRegionTransaction>
    PrepareTransaction(std::span<const RegionUpdate>, const BindingValues &, bool replacement);
    void CollectPairs(Node &, Scene &, Node &, std::vector<std::pair<Node *, Node *>> &);
    void PrepareContentPublication(const std::vector<std::pair<Node *, Node *>> &);
    void CommitValues(const std::vector<std::pair<Node *, Node *>> &) noexcept;
    void CollectNodes(const Node &, std::vector<const Node *> &) const;
    using RegionPairs = std::vector<std::pair<Node *, const Node *>>;

    Blueprint CurrentBlueprint(const Node &) const;
    Blueprint BuildRegionBlueprint(std::span<const RegionUpdate>, bool replacement) const;
    const Node *ProjectRegionNode(const Node &, Scene &, std::size_t depth, bool writable) const;
    const Node *Find(contracts::NodeId id) const;
    Node *EditNode(contracts::NodeId id);
    const Node *Parent(const Node &) const;
    NodeRange<const Node> Children(const Node &) const;
    NodeRange<Node> MutableChildren(const Node &);
    bool IsVisible(const Node &) const;
    const PropertyDescriptor *NodeProperty(const Node &, DslProperty) const;
    bool ValidNodeProperty(const Node &, DslProperty, const PropertyValue &) const;
    bool CanSetNodeProperty(const Node &, DslProperty, const PropertyValue &) const;
    bool NodeSupportsState(const Node &, DslProperty) const;
    bool NodeSupportsTransition(const Node &, DslProperty) const;
    bool SetPropertyAt(contracts::NodeId id, DslProperty property, PropertyValue value,
                       std::uint64_t now);
    bool RetargetPresentation(Node &node, DslProperty property, const PropertyValue &previous,
                              const PropertyValue &target, std::uint64_t now);
    void ApplyPresentation(const Node &node, SnapshotNode &snapshot) const;
    bool HasPresentationTransition(const Node &node, DslProperty property) const noexcept;
    void ApplyProjectedPresentation(const Node &node, const InteractionState &owner_state,
                                    SnapshotNode &snapshot) const;
    void PrepareNodeStates(Node &);
    void PrepareInteractionTree();
    bool AdvanceRegionValidation(PreparedRegionTransaction &);
    void ValidateInteractionNode(const Node &, const Node *&, bool &) const;
    void BindInteractionNode(const Node &, const Node *&, bool &);
    void ValidateInteractionTree(const Node &, const Node *, bool) const;
    void BindInteractionTree(const Node &, const Node *, bool);
    bool IsStateProperty(const Node &, DslProperty) const noexcept;
    PropertyValue EffectiveProperty(const Node &, DslProperty) const;
    void ResolveStateTargets(std::uint64_t now, bool animate);
    void ResolveNodeStateTargets(Node &, std::uint64_t now, bool animate) noexcept;
    void ApplySnapshotProperty(SnapshotNode &, DslProperty, const PropertyValue &) const;
    void RecordAnimationSample(std::uint64_t now) noexcept;
    void CancelAnimations() noexcept;
    void CancelHiddenAnimations() noexcept;
    void ReconcileCommittedAnimations(const std::vector<std::pair<Node *, Node *>> &pairs) noexcept;
    void DropAnimationsForNodes(const std::vector<const Node *> &nodes) noexcept;
    void CaptureRegionExitGhosts(const std::vector<const Node *> &removed);
    void SpawnRegionEnterTracks(const std::vector<const Node *> &added, std::uint64_t now);
    std::vector<contracts::DrawCommand> BuildExitGhostCommands() const;
    void ApplyCachedProperty(Node &node, DslProperty property, const PropertyValue &value);
    PropertyValue CurrentProperty(const Node &node, DslProperty property) const;
    std::optional<HitResult> Hit(const Node &node, contracts::LogicalPoint point) const;
    std::optional<HitResult> Hit(const InputSnapshotNode &, contracts::LogicalPoint,
                                 const InputSnapshot &) const;
    struct RootInputSnapshotWork;
    struct InputSnapshotWork;
    void UpdateInputSnapshot();
    void UpdateRootSurfaceInputSnapshot(bool force = false);
    bool IsPopupInputSnapshot(const InputSnapshot *) const noexcept;
    void DropPopupSurfaceAdoption();
    std::optional<ScrollMetrics> PopupScrollInfo(contracts::NodeId) const;
    bool ScrollPopupTo(contracts::NodeId, double);
    bool RevealPopupScrollTarget(contracts::NodeId);
    void ApplyPopupScrollOffsets(SceneSnapshot &) const;
    static std::uint64_t NextInputSceneId();
    bool IsEnabled(const Node &node) const;
    bool InOwnerModalScope(const Node &) const noexcept;
    bool CanTraverseOwnerModal(const Node &) const noexcept;
    bool CurrentOwnerModalSnapshot(const InputSnapshot *) const noexcept;
    void ReconcileOwnerModal() noexcept;
    void FinishOwnerModal(OwnerModalCloseReason) noexcept;
    void RestoreOwnerModalFocus(const OwnerModalState &) noexcept;
    bool HandleOwnerModalInput(const contracts::WindowEvent &,
                               const std::shared_ptr<const InputSnapshot> &, bool submitted);
    static bool IsInputCleanupEvent(const contracts::WindowEvent &) noexcept;
    bool IsInteractive(contracts::NodeId id) const;
    bool IsInteractive(contracts::NodeId id, const InputSnapshot *) const;
    std::optional<HitResult> InputHit(contracts::LogicalPoint,
                                      const std::shared_ptr<const InputSnapshot> &, bool) const;
    void TrackInputTarget(contracts::NodeId id);
    std::uint64_t StartGesture(contracts::NodeId, contracts::InputSource, bool touch,
                               contracts::InputContactId, std::uint32_t serial,
                               contracts::LogicalPoint, std::uint64_t time_ns,
                               const std::shared_ptr<const InputSnapshot> &);
    void MoveGesture(std::uint64_t id, contracts::LogicalPoint, std::uint64_t time_ns) noexcept;
    bool FinishGesture(std::uint64_t id, contracts::GesturePhase,
                       std::uint64_t time_ns = 0) noexcept;
    bool IsDragging(std::uint64_t id) const noexcept;
    bool IsGestureActive(std::uint64_t id) const noexcept;
    void ReconcileGestures() noexcept;
    bool RefreshInputStates() noexcept;
    bool ReconcileInput() noexcept;
    void PrepareInputGeometry();
    void RefreshInputGeometry() noexcept;
    void CancelSeatInput(std::uint64_t seat) noexcept;
    void CancelControlCapture(contracts::NodeId node) noexcept;
    std::string_view InputAction(const Node &node) const;
    EventBinding ClickEventBinding(const Node &node, std::string_view fallback_action) const;
    void UpdateHoverEvents(InteractionResult &result, const Node *hovered) noexcept;
    std::uint64_t ControlRevision(const Node &node) const;
    bool Selected(const Node &node) const;
    bool ValidChoiceAssignment(const Node &node, DslProperty property,
                               const PropertyValue &value) const;
    void ValidateChoiceNode(const Node &node) const;
    void ValidateChoiceTree(const Node &node) const;
    bool ValidSliderAssignment(const Node &, DslProperty, const PropertyValue &) const;
    void ValidateSliderNode(const Node &node) const;
    void ValidateSliderTree(const Node &node) const;
    struct GlobalValidation;
    bool AdvanceGlobalValidation(GlobalValidation &) const;
    void ValidatePopupNode(const Node &, GlobalValidation &) const;
    void ValidateTooltipNode(const Node &, GlobalValidation &) const;
    void ValidateTooltipTree() const;
    void ValidateTooltipContentNode(const Node &, std::size_t &, bool tooltip_root) const;
    void ObserveTooltipInput(const contracts::WindowEvent &,
                             const std::shared_ptr<const InputSnapshot> &, bool);
    void InvalidateTooltipGeometry() noexcept;
    bool ReconcileTooltipAvailability() noexcept;
    bool SetTooltipPresentation(contracts::NodeId, contracts::NodeId) noexcept;
    contracts::NodeId TooltipForAnchor(contracts::NodeId) const;
    void ReconcilePopup();
    bool HandlePopupInput(const contracts::WindowEvent &,
                          const std::shared_ptr<const InputSnapshot> &, bool);
    bool HandlePopupActivation(const Activation &, std::uint64_t seat);
    bool BackPopup();
    bool HandleMenuKey(const contracts::KeyEvent &, const InputSnapshot *, bool);

    bool InPopupScope(const Node &) const;
    void ValidateScrollNode(const Node &node) const;
    void ValidateScrollTree(const Node &node) const;
    bool HandleScrollInput(const contracts::WindowEvent &,
                           const std::shared_ptr<const InputSnapshot> &, bool submitted);
    void RevealScrollTarget(contracts::NodeId id);
    void CancelScrolledInput(const Node &content) noexcept;
    bool DescendantOf(const Node *node, const Node &parent) const noexcept;
    void TranslateScrolledTree(Node &node, double delta) noexcept;
    void ApplyScrollVisuals(struct SceneSnapshot &snapshot) const;
    void ApplyScrollVisualsNode(SceneSnapshot &, const Node *) const;
    bool CurrentScrollGeometry(const Node &, const InputSnapshot &) const;
    contracts::LogicalRect SliderTrack(const Node &node) const;
    contracts::LogicalRect SliderTrack(const Node &node, contracts::LogicalRect bounds) const;
    double SliderPresentedValue(const Node &node) const;
    void ApplySliderVisuals(struct SceneSnapshot &snapshot) const;
    void ApplySliderVisualsNode(SceneSnapshot &, const Node *) const;
    bool HandleSliderInput(const contracts::WindowEvent &,
                           const std::shared_ptr<const InputSnapshot> &, bool submitted);
    void StartSlider(Node &, contracts::InputSource, std::uint32_t key,
                     contracts::LogicalRect track);
    void PreviewSlider(std::size_t index, double value);
    void FinishSlider(std::size_t index, ValueCancelReason reason) noexcept;
    void ReconcileSliders() noexcept;
    void ReconcileSliderGeometry(const InputSnapshot &) noexcept;
    std::vector<const Node *> ChoiceOptions(const Node &group, const InputSnapshot *snapshot,
                                            bool submitted) const;
    const Node *ChoiceTabStop(const Node &group, const InputSnapshot *snapshot,
                              bool submitted) const;
    std::optional<Activation> HandleChoiceKey(const contracts::KeyEvent &event,
                                              const InputSnapshot *snapshot, bool submitted);
    std::optional<ControlEdit> CommitControl(const Activation &activation);
    contracts::NodeId ResolveSeatFocus(std::uint64_t seat);
    bool SetInputFocus(contracts::NodeId id, std::uint64_t seat, bool visible);
    bool MoveInputFocus(std::uint64_t seat, bool reverse, const InputSnapshot *snapshot = nullptr,
                        bool submitted = false);
    void MoveInputPointer(contracts::InputSource source, contracts::LogicalPoint point,
                          const std::shared_ptr<const InputSnapshot> &snapshot = {},
                          bool submitted = false);
    void LeaveInputPointer(contracts::InputSource source, bool cancel, std::uint64_t time_ns = 0);
    std::optional<Activation> HandleInputButton(const contracts::PointerButtonEvent &,
                                                const std::shared_ptr<const InputSnapshot> &, bool);
    std::optional<Activation> HandleInputKey(const contracts::KeyEvent &, const InputSnapshot *,
                                             bool);
    bool HandleTextInput(const contracts::WindowEvent &, InteractionResult &,
                         const std::shared_ptr<const InputSnapshot> &, bool);
    std::shared_ptr<const PreparedTextLayout> BuildPreparedTextLayout(const Node &) const;
    std::optional<PreparedTextVisualUpdate> ComputeTextVisual(const Node &, SnapshotNode &) const;
    void ApplyTextVisualUpdate(PreparedTextVisualUpdate &&);
    void HandleTouchDown(const contracts::TouchDownEvent &,
                         const std::shared_ptr<const InputSnapshot> &, bool);
    void HandleTouchMotion(const contracts::TouchMotionEvent &,
                           const std::shared_ptr<const InputSnapshot> &, bool);
    std::optional<Activation> HandleTouchUp(const contracts::TouchUpEvent &,
                                            const std::shared_ptr<const InputSnapshot> &, bool);
    void CancelTouchInput(contracts::InputSource, std::uint64_t time_ns = 0) noexcept;
    void RefreshTouchGeometry() noexcept;
    InteractionResult DispatchInput(const contracts::WindowEvent &,
                                    const std::shared_ptr<const InputSnapshot> &, bool);
    SceneRegionShape RegionShape(const Node &, const SceneRegionPlacement * = nullptr) const;
    void CollectSurfaceEffects(const Node &, std::vector<SceneRegionShape> &,
                               std::vector<contracts::SurfaceEffectRegion> &,
                               const SceneRegionPlacement * = nullptr) const;
    void AddInputRegion(const SceneRegionShape &, const std::vector<SceneRegionShape> &,
                        std::vector<contracts::SurfaceInputRegion> &) const;
    void CollectInputRegions(const Node &, std::vector<SceneRegionShape> &,
                             std::vector<contracts::SurfaceInputRegion> &,
                             const SceneRegionPlacement * = nullptr) const;
    void PrepareScrolledContours(const Node &, SceneRegionPlacement &) const;
    std::vector<contracts::SurfaceInputRegion>
    PrepareScrolledRegions(const SceneRegionPlacement &) const;
    void Invalidate(Dirty affected);

    struct PopupFrame {
        contracts::NodeId node, trigger;
        std::uint64_t token;
    };

    std::vector<PopupFrame> popup_stack_;
    std::uint64_t popup_epoch_{};
    std::unique_ptr<PopupSession> popup_session_;
    contracts::NodeId active_popup_;
    std::uint64_t popup_seat_{};
    contracts::NodeId active_tooltip_, tooltip_anchor_;
    std::unique_ptr<TooltipState> tooltip_state_;

    struct PopupRelease {
        contracts::InputSource source;
        contracts::PointerButton button;
    };

    std::vector<PopupRelease> popup_releases_;
    std::optional<contracts::InputSource> popup_escape_;
    Node *root_{};
    std::unique_ptr<NodeRecords> node_records_;
    std::unique_ptr<NodeViews> node_views_;
    // Node lifetime is independent of parent/child topology.
    std::vector<std::unique_ptr<Node>> node_owners_;
    ShapeText shaper_;
    contracts::ResourceId font_{};
    contracts::LogicalSize viewport_{};
    std::vector<const Node *> nodes_;
    std::size_t node_count_{};
    // One namespace for all candidates of this Scene. Aborts never return epochs.
    std::uint64_t next_region_generation_{2};
    std::unordered_map<std::string, contracts::NodeId> regions_;

    struct BindingTarget {
        contracts::NodeId node;
        DslProperty property;
    };

    std::unordered_map<std::string, std::vector<BindingTarget>> bindings_;
    std::unordered_map<std::uint64_t, contracts::NodeId> keyed_nodes_;
    Dirty dirty_{Dirty::Layout | Dirty::Paint};
    std::uint64_t transaction_revision_{1};
    std::uint64_t generation_{0};
    std::uint64_t pixels_revision_{1};
    std::uint64_t build_calls_{0}, layout_count_{0};
    // Preparation ownership survives resolved-tree invalidation and region mounts.
    std::shared_ptr<PaintBuilderState> paint_state_;
    std::shared_ptr<RenderTree> render_tree_;
    std::shared_ptr<RenderTree> retired_render_tree_;
    std::unique_ptr<Scene> retired_region_;
    bool RetireRegionStep();
    std::shared_ptr<const SceneSnapshot> popup_snapshot_;
    std::shared_ptr<const PopupSurfaceSource> popup_surface_source_;
    contracts::WindowId popup_snapshot_window_;
    std::uint64_t popup_snapshot_revision_{}, popup_snapshot_pixels_revision_{};
    std::uint64_t popup_parent_configure_generation_{};
    mutable std::shared_ptr<const PopupSurfacePrepared> popup_surface_prepared_;
    mutable PopupSurfacePreparationStats popup_surface_preparation_stats_;
    struct NodePatchApplier;
    struct PropertyBinder;
    struct PopupSurfaceAdoption;
    std::unique_ptr<PopupSurfaceAdoption> popup_surface_adoption_;
    std::unique_ptr<AnimationState> animation_state_;
    bool state_styles_dirty_{true}, has_motion_nodes_{false};
    std::unique_ptr<InputState> input_state_;
    std::unique_ptr<OwnerModalState> owner_modal_;
    std::uint64_t owner_modal_epoch_{};
    std::vector<OwnerModalClosure> owner_modal_closures_;
    std::vector<contracts::InputSource> owner_modal_escape_;
    bool owner_presentation_input_blocked_{};
    std::shared_ptr<const InputSnapshot> input_snapshot_;
    std::shared_ptr<const InputSnapshot> root_surface_input_snapshot_;
    std::shared_ptr<const InputSnapshot> root_surface_input_source_;
    std::uint64_t input_snapshot_version_{};
    const std::uint64_t input_scene_id_{NextInputSceneId()};
    std::uint64_t applied_input_version_{};
    std::uint64_t applied_owner_modal_epoch_{};
    bool input_snapshot_dirty_{true};
    AnimationSampleStamp animation_sample_{};
    bool hit_geometry_dirty_{true};
    mutable bool input_dirty_{true};
    mutable std::vector<contracts::SurfaceInputRegion> input_regions_;
    std::optional<contracts::ThemeSnapshot> theme_;
};

} // namespace prism::runtime
