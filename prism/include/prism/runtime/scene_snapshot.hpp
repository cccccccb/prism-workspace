#pragma once
#include "prism/contracts/contour.hpp"
#include "prism/contracts/panel_contour.hpp"
#include "prism/runtime/presentation.hpp"
#include "prism/runtime/scene.hpp"
#include <memory>

namespace prism::runtime {

struct TextTransitionData {
    contracts::TextMotion mode{contracts::TextMotion::None};
    std::string old_text;
    std::string new_text;
    std::shared_ptr<const ShapedText> old_shaped;

    bool operator==(const TextTransitionData &other) const noexcept
    {
        return mode == other.mode && old_text == other.old_text && new_text == other.new_text &&
               old_shaped == other.old_shaped;
    }
};

struct TextTransitionVisual {
    std::shared_ptr<const TextTransitionData> data;
    double progress{0.0};

    bool Active() const noexcept
    {
        return data != nullptr;
    }

    bool operator==(const TextTransitionVisual &other) const noexcept
    {
        if (progress != other.progress) {
            return false;
        }
        if (data == other.data) {
            return true;
        }
        return data && other.data && *data == *other.data;
    }
};

// Immutable input to RenderTreeBuilder after LayoutEngine has resolved geometry.
// Indexed by NodeId.index; no pointers to live Scene nodes escape this value.
struct SnapshotNode {
    contracts::NodeId id{};
    Kind kind{Kind::Card};
    contracts::NodeId popup_anchor;
    std::optional<contracts::LogicalRect> popup_anchor_rect;
    contracts::NodeId tooltip_anchor;
    contracts::NodeId parent;
    Style style{};
    VisualPresentation presentation{};
    std::string text;
    std::string placeholder;
    std::string icon;
    std::string stream_id;
    double value{0};
    double scroll_offset{}, scroll_content_height{};
    bool checked{false};
    InteractionState interaction{};
    contracts::ResourceId image{};
    contracts::LogicalSize intrinsic_size{};
    bool image_ready{false};
    contracts::LogicalRect bounds{};
    std::optional<contracts::LogicalRect> flip_bounds_override;
    std::shared_ptr<const contracts::Contour> contour_source;
    std::shared_ptr<const contracts::Contour> contour;
    std::optional<contracts::PanelContourSpec> contour_spec;
    std::optional<contracts::PanelContourRequest> contour_request;
    std::shared_ptr<const contracts::Contour> contour_prepared;
    std::optional<PopupPlacement> popup_placement;
    ShapedText shaped{};
    ShapedText placeholder_shaped{};
    TextTransitionVisual text_transition{};
    std::vector<contracts::LogicalRect> text_selection;
    std::vector<std::pair<contracts::LogicalRect, contracts::Color>> text_decorations;
    contracts::LogicalRect text_caret{};
    std::vector<contracts::NodeId> children;
    std::uint64_t revision{0};
    double axis_layout_scale{1.0};
    std::optional<bool> presentation_scope_override;
    bool cache_boundary{false};
    bool has_width_dependent_text{false};
};

struct ControlStyle {
    contracts::Color hover{};
    contracts::Color focus{};
    contracts::Color toggle_knob{};
    double focus_width{2.0};
    double toggle_inset{2.0};
    double toggle_knob_radius{9.0};
    double toggle_track_radius{11.0};
    double inner_shadow_y{1.0};
    bool operator==(const ControlStyle &) const = default;
};

ControlStyle ResolveControlStyle(const contracts::ThemeSnapshot &theme) noexcept;

struct SceneSnapshot {
    contracts::NodeId root{};
    std::vector<SnapshotNode> nodes;
    ControlStyle controls{};
    std::string icon_theme{"prism-default"};
    contracts::IconPalette icon_palette{};
    const SnapshotNode &Get(contracts::NodeId id) const;
    SnapshotNode &Get(contracts::NodeId id);
};
} // namespace prism::runtime
