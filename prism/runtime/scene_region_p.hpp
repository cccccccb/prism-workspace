#pragma once
#include "prism/contracts/display_list_validation.hpp"
#include "prism/contracts/paint_content.hpp"
#include "prism/runtime/layout_engine.hpp"
#include "prism/runtime/region_transaction.hpp"
#include "scene_binding_work_p.hpp"
#include "scene_node_layout_p.hpp"

namespace prism::runtime {
struct PreparedRegionTransaction::LayoutPreparation {
    enum class Phase { Bindings, Reconcile, Styles, Prepare, Capture, Compute, Apply, Done };
    Phase phase{Phase::Bindings};
    std::unique_ptr<Scene::BindingProjection> bindings;
    std::uint64_t style_time{};
    std::size_t cursor{};
    SceneSnapshot snapshot;
    std::unique_ptr<LayoutWork> work;
};

struct PreparedRegionTransaction::PublicationValidation {
    enum class Phase {
        Capture,
        Bindings,
        Viewport,
        Build,
        Expand,
        Commands,
        Metrics,
        Effects,
        Input,
        Retained,
        Replacements,
        Slots,
        Done
    };

    struct LiveState {
        contracts::NodeId id, popup_anchor;
        std::uint64_t popup_token{};
        double scroll_offset{};
        contracts::ResourceId image;
        contracts::LogicalSize intrinsic_size;
        bool image_ready{};
        bool operator==(const LiveState &) const = default;
    };

    struct CaptureFrame {
        contracts::NodeId id;
        std::size_t child{};
        bool entered{};
    };

    Phase phase{Phase::Capture};
    BindingValues values;
    std::vector<CaptureFrame> capture;
    std::unique_ptr<Scene::BindingProjection> bindings;
    std::vector<LiveState> live;
    std::vector<NodeLayoutState> live_layout;
    std::vector<bool> retained_slots;
    std::vector<contracts::NodeId> changed, replacements, added, removed;
    // Scratch addresses are populated only in the synchronous commit call.
    Scene::RegionPairs pairs;
    std::vector<std::pair<Scene::Node *, Scene::Node *>> changed_pairs, replacement_pairs;
    std::vector<const Scene::Node *> added_nodes, removed_nodes;
    std::size_t cursor{}, effects{};
    bool viewport_valid{};
    std::uint64_t candidate_revision{};
    std::optional<contracts::DisplayList> list;
    std::unique_ptr<contracts::PaintExpansionWork> expansion;
    std::unique_ptr<contracts::PaintCommandView> commands;
    std::unique_ptr<contracts::PaintValidationWork> numeric;
};

// A shaping callback may reference an SDK owner. Borrow it only for a checked,
// synchronous projection; never retain it in a candidate between owner turns.
class PreparedRegionTransaction::ShapingScope {
public:
    ShapingScope(PreparedRegionTransaction &, const Scene &);
    ~ShapingScope();
    ShapingScope(const ShapingScope &) = delete;
    ShapingScope &operator=(const ShapingScope &) = delete;

private:
    Scene &candidate_;
};
} // namespace prism::runtime
