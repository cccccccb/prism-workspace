#pragma once

#include "prism/runtime/display_list_builder.hpp"
#include "prism/runtime/frame_build.hpp"
#include "prism/runtime/layout_engine.hpp"

#include "popup_surface_p.hpp"
#include "scene_input_work_p.hpp"
#include "scene_text_preparation_p.hpp"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace prism::runtime {
struct Scene::FrameBuildSourceIdentity {
    std::uint64_t transaction_revision{};
    std::uint64_t pixels_revision{};
    std::uint64_t theme_generation{};
    std::uint64_t popup_epoch{};
    std::uint64_t owner_modal_epoch{};
    std::uint64_t input_snapshot_version{};
    contracts::LogicalSize viewport{};
    contracts::NodeId active_popup{};
    contracts::NodeId active_tooltip{};
    contracts::NodeId tooltip_anchor{};
    bool has_popup_presentation{};
    std::optional<PopupSurfaceIdentity> popup_adoption_identity{};
    std::uint64_t popup_parent_configure_generation{};
    bool hit_geometry_dirty{};
    bool input_snapshot_dirty{};
    bool state_styles_dirty{};
    Dirty dirty{Dirty::None};

    bool operator==(const FrameBuildSourceIdentity &) const = default;
};

struct Scene::PreparedTextVisualUpdate {
    contracts::NodeId id{};
    std::shared_ptr<const PreparedTextLayout> layout;
    std::vector<std::pair<std::size_t, contracts::LogicalRect>> hit_cells;
    double scroll_x{};
    double scroll_y{};
    bool layout_changed{};
    bool cells_changed{};
    bool scroll_changed{};
    bool clear_reveal{};
};

struct PreparedFlipStart {
    contracts::NodeId node;
    contracts::LogicalRect target_bounds{};
    double dx{0.0};
    double dy{0.0};
    double dw{0.0};
    double dh{0.0};
    double vx{0.0};
    double vy{0.0};
    double vw{0.0};
    double vh{0.0};
    bool box_morph{false};
    bool has_backdrop{false};
};

struct Scene::BuildPreparation {
    enum class Phase {
        Start,
        Capture,
        LayoutStart,
        Layout,
        Contours,
        AttachedContours,
        Floating,
        InputGeometry,
        Presentation,
        Flip,
        Text,
        ScrollOffsets,
        Scroll,
        Slider,
        InputSnapshot,
        PopupSurface,
        RootInputSnapshot,
        RenderStart,
        Render,
        PaintStart,
        Paint,
        Done
    };
    Phase phase{Phase::Start};
    std::size_t cursor{};
    contracts::WindowId window;
    FrameBuildOptions options{};
    FrameBuildSourceIdentity source{};
    bool input_only{}, empty_scene{}, layout_changed{}, separate_surface{}, native_visible{};
    bool exclude_native_from_parent{}, popup_inline_rendered{};
    bool close_popup_unavailable{}, hide_tooltip_unavailable{};
    bool revoke_popup_adoption{}, popup_fallback_rejected{}, popup_fallback_rebuilt{};
    bool popup_metadata_refreshed{}, failed{}, stale{};
    std::uint64_t close_popup_token{};
    std::uint64_t popup_parent_configure_generation{};
    contracts::NodeId hide_tooltip_node{};
    contracts::NodeId native_root;
    SceneSnapshot snapshot;
    std::shared_ptr<const SceneSnapshot> popup_snapshot_view;
    std::shared_ptr<PopupSurfaceSource> popup_source;
    std::optional<PopupSurfaceRequest> popup_request;
    std::optional<PopupSurfacePlan> popup_plan;
    std::optional<PopupSurfaceIdentity> rejected_popup_identity;
    std::string popup_diagnostic;
    std::vector<std::pair<contracts::NodeId, InteractionState>> projected_states;
    std::vector<PreparedFlipStart> prepared_flips;
    bool flip_composite_dirty{false};
    std::vector<PreparedTextVisualUpdate> text_updates;
    std::unique_ptr<InputSnapshotWork> input;
    std::unique_ptr<RootInputSnapshotWork> root_input;
    PreparedInputSnapshots prepared_input;
    std::unique_ptr<LayoutWork> layout;
    std::shared_ptr<const RenderTree> previous_render_tree;
    std::unique_ptr<RenderTreeBuildWork> render;
    std::shared_ptr<PaintBuilderState> paint_state;
    std::unique_ptr<DisplayListBuildWork> paint;
    std::shared_ptr<RenderTree> next;
    std::optional<contracts::DisplayList> result;

    void Next(Phase value)
    {
        phase = value;
        cursor = 0;
    }
};
} // namespace prism::runtime
