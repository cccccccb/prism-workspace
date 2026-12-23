#include "popup_surface_p.hpp"
#include "prism/contracts/display_list_validation.hpp"
#include "prism/contracts/rounded_region.hpp"
#include "prism/runtime/display_list_builder.hpp"
#include "prism/runtime/layout_engine.hpp"
#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/text_buffer.hpp"
#include "scene_contour_p.hpp"
#include "scene_text_preparation_p.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
using Rect = contracts::LogicalRect;

bool ShapeContains(const SnapshotNode &node, contracts::LogicalPoint point,
                   bool include_edges = false)
{
    return node.contour ? contracts::ContourContains(*node.contour, point)
                        : contracts::RoundedRegionContains(point, {node.bounds, node.style.radius},
                                                           include_edges);
}

bool VisibleAnchorPoint(const SceneSnapshot &snapshot, contracts::NodeId id,
                        contracts::LogicalPoint point)
{
    const auto *node = &snapshot.Get(id);
    if (!node->style.visible || !ShapeContains(*node, point)) {
        return false;
    }
    while (node->parent) {
        node = &snapshot.Get(node->parent);
        if (!node->style.visible ||
            ((node->style.ClipsContent() || node->kind == Kind::ScrollView) &&
             !ShapeContains(*node, point))) {
            return false;
        }
    }
    return true;
}

PopupPlacement FinalPlacement(const SceneSnapshot &snapshot, const PopupSurfaceRequest &request,
                              Rect window)
{
    PopupPlacement placement{window, PopupSide::EdgePanel, false, false, request.anchor};
    const auto &popup = snapshot.Get(request.active_node);
    if (!popup.contour_spec) {
        return placement;
    }
    // Place the canonical, quantized attachment against the integer native
    // window edge; independent rounding of body and neck must not overshoot it.
    const double neck = std::round(contracts::PanelNeckHeight(*popup.contour_spec) * 256) / 256;
    if (neck <= 0 || window.height <= neck) {
        return placement;
    }

    Rect body = window;
    if (window.y >= request.anchor.y + request.anchor.height) {
        placement.side = PopupSide::Below;
        body.y += neck;
    } else if (window.y + window.height <= request.anchor.y) {
        placement.side = PopupSide::Above;
    } else {
        return placement;
    }
    body.height -= neck;
    const double left = request.anchor.x - body.x;
    const auto center = contracts::PanelAttachmentCenter(
        {body.width, body.height}, *popup.contour_spec, left + request.anchor.width / 2, left,
        left + request.anchor.width);
    if (!center ||
        !VisibleAnchorPoint(snapshot, request.trigger,
                            {body.x + *center, request.anchor.y + request.anchor.height / 2})) {
        placement.side = PopupSide::EdgePanel;
        if (request.desired_body.height > 0 && window.height > request.desired_body.height) {
            placement.bounds.height = request.desired_body.height;
        }
        return placement;
    }
    placement.bounds = body;
    return placement;
}

void ValidateSubtree(const SceneSnapshot &snapshot, contracts::NodeId id, bool dialog)
{
    const auto &node = snapshot.Get(id);
    if (!node.style.visible) {
        return;
    }
    const auto &p = node.presentation;
    if ((dialog || node.kind != Kind::Visual) &&
        (p.translate_x != 0 || p.translate_y != 0 || p.scale_x != 1 || p.scale_y != 1 ||
         (dialog && p.rotate_x_degrees != 0))) {
        throw std::invalid_argument("Popup surface export cannot transform interactive geometry");
    }
    for (auto child : node.children) {
        ValidateSubtree(snapshot, child, dialog);
    }
}

Rect PaintBounds(const SnapshotNode &popup)
{
    Rect bounds = popup.contour ? contracts::ContourBounds(*popup.contour) : popup.bounds;
    double left = bounds.x - 2;
    double top = bounds.y - 2;
    double right = bounds.x + bounds.width + 2;
    double bottom = bounds.y + bounds.height + 2;
    auto expand_shadow = [&](double blur, double ox, double oy, double spread) {
        const double pad = std::ceil(3 * blur + std::max(0.0, spread)) + 4;
        left = std::min(left, bounds.x + ox - pad);
        right = std::max(right, bounds.x + bounds.width + ox + pad);
        top = std::min(top, bounds.y + oy - pad);
        bottom = std::max(bottom, bounds.y + bounds.height + oy + pad);
    };
    if (popup.style.shadow_color.a || popup.style.shadow_gradient) {
        expand_shadow(popup.style.shadow_blur, popup.style.shadow_x, popup.style.shadow_y,
                      popup.style.shadow_spread);
    }
    if (popup.style.ambient_shadow_color.a && popup.style.ambient_shadow_blur > 0) {
        expand_shadow(popup.style.ambient_shadow_blur, 0.0, popup.style.ambient_shadow_y,
                      popup.style.ambient_shadow_spread);
    }
    return {std::floor(left), std::floor(top), std::ceil(right) - std::floor(left),
            std::ceil(bottom) - std::floor(top)};
}

void ValidateAncestorPaint(const SceneSnapshot &snapshot, const SnapshotNode &popup, Rect paint,
                           bool dialog)
{
    auto parent = popup.parent;
    while (parent) {
        const auto &node = snapshot.Get(parent);
        const auto &p = node.presentation;
        if ((!dialog && node.kind == Kind::Visual) || p.translate_x != 0 || p.translate_y != 0 ||
            p.scale_x != 1 || p.scale_y != 1 || p.opacity != 1 || p.rotate_x_degrees != 0) {
            throw std::invalid_argument("Popup surface export cannot preserve ancestor transforms");
        }
        // A Dialog starts a native window boundary; the owner's root frame no
        // longer clips its shadow. Content viewports retain their own clipping.
        const bool owner_window =
            dialog && node.id == snapshot.root && node.kind != Kind::ScrollView;
        if (!owner_window && (node.style.ClipsContent() || node.kind == Kind::ScrollView)) {
            if (node.contour) {
                throw std::invalid_argument(
                    "Popup surface export cannot preserve ancestor contours");
            }
            for (auto corner : std::array<contracts::LogicalPoint, 4>{
                     {{paint.x, paint.y},
                      {paint.x + paint.width, paint.y},
                      {paint.x, paint.y + paint.height},
                      {paint.x + paint.width, paint.y + paint.height}}}) {
                if (!ShapeContains(node, corner, true)) {
                    throw std::invalid_argument(
                        "Popup surface export would lose ancestor clipping");
                }
            }
        }
        parent = node.parent;
    }
}

void TranslateSubtree(SceneSnapshot &snapshot, contracts::NodeId id, contracts::LogicalPoint origin)
{
    auto &node = snapshot.Get(id);
    node.bounds.x -= origin.x;
    node.bounds.y -= origin.y;
    if (node.contour) {
        auto contour = *node.contour;
        for (auto &point : contour.points) {
            point.x -= origin.x;
            point.y -= origin.y;
        }
        contracts::ValidateContour(contour);
        node.contour = std::make_shared<const contracts::Contour>(std::move(contour));
    }
    for (auto child : node.children) {
        TranslateSubtree(snapshot, child, origin);
    }
}

void ComputePopupTextEditors(SceneSnapshot &snapshot, const PopupSurfaceSource &source,
                             const ShapeText &shaper, contracts::ResourceId font)
{
    for (const auto &editor : source.text_editors) {
        auto &item = snapshot.Get(editor.node);
        if (!item.style.visible || item.bounds.width <= 0.0 || item.bounds.height <= 0.0) {
            continue;
        }
        const std::uint64_t scene_id = editor.layout ? editor.layout->scene : 0;
        const TextLayoutKey key{scene_id,
                                font,
                                item.kind,
                                item.style.BuildFontSpec(),
                                item.style.font_size,
                                item.style.line_height};
        const auto prepared = PrepareTextLayout(key, item.text, {}, shaper, editor.layout);
        const TextEditorProjectionInput input{editor.cursor, editor.anchor, editor.scroll_x,
                                              editor.scroll_y, editor.reveal};
        ProjectTextEditorVisual(*prepared, input, item, shaper);
    }
}
} // namespace

PopupSurfacePlan PreparePopupSurfaceValues(const PopupSurfaceRequest &request,
                                           const PopupSurfaceConfigure &configure,
                                           const ShapeText &shaper, contracts::ResourceId font,
                                           const PopupSurfacePrepared *previous)
{
    auto snapshot = *request.source->snapshot;
    const bool dialog = request.kind == ChildSurfaceKind::Dialog;
    ValidateSubtree(snapshot, request.active_node, dialog);
    Rect window = configure.window_bounds;
    PopupPlacement placement;
    bool layout_reused = dialog;
    if (dialog) {
        if (window.width != request.desired_geometry.width ||
            window.height != request.desired_geometry.height) {
            throw std::invalid_argument("Dialog configure requires the resolved layout size");
        }
        window = request.anchor;
        placement.bounds = window;
    } else {
        window.x += request.parent_window_geometry.x;
        window.y += request.parent_window_geometry.y;
        placement = FinalPlacement(snapshot, request, window);
        layout_reused = ReusePopupLayout(snapshot, request, configure, placement.bounds, previous);
        if (!layout_reused) {
            LayoutEngine::ComputeSubtree(snapshot, request.active_node, placement.bounds, shaper);
        }
    }
    auto &popup = snapshot.Get(request.active_node);
    if (!dialog) {
        popup.popup_placement = placement;
        ApplyPopupControlVisuals(snapshot, *request.source);
        ComputePopupTextEditors(snapshot, *request.source, shaper, font);
        PrepareSceneContours(snapshot);
    }
    const auto functional =
        dialog ? DialogSurfaceBounds(snapshot, request.active_node)
               : (popup.contour ? contracts::ContourBounds(*popup.contour) : popup.bounds);
    if (functional.x < window.x || functional.y < window.y ||
        functional.x + functional.width > window.x + window.width ||
        functional.y + functional.height > window.y + window.height) {
        throw std::invalid_argument("Child functional contour exceeds native window geometry");
    }
    Rect paint =
        dialog ? DialogSurfacePaintBounds(snapshot, request.active_node) : PaintBounds(popup);
    if (!dialog) {
        const double left = std::min(paint.x, std::floor(window.x));
        const double top = std::min(paint.y, std::floor(window.y));
        const double right = std::max(paint.x + paint.width, std::ceil(window.x + window.width));
        const double bottom = std::max(paint.y + paint.height, std::ceil(window.y + window.height));
        paint = {left, top, right - left, bottom - top};
    }
    if (!std::isfinite(paint.x) || !std::isfinite(paint.y) || !std::isfinite(paint.width) ||
        !std::isfinite(paint.height) || paint.width <= 0 || paint.height <= 0 ||
        paint.width > 4096 || paint.height > 4096) {
        throw std::invalid_argument("Popup surface paint buffer exceeds supported bounds");
    }
    ValidateAncestorPaint(snapshot, popup, paint, dialog);

    PopupSurfacePlan plan;
    plan.request = request;
    plan.configure_generation = configure.configure_generation;
    plan.body_bounds = placement.bounds;
    plan.surface_origin = {paint.x, paint.y};
    plan.buffer_size = {static_cast<std::uint32_t>(paint.width),
                        static_cast<std::uint32_t>(paint.height)};
    plan.window_geometry = {window.x - paint.x, window.y - paint.y, window.width, window.height};
    plan.body_geometry = {placement.bounds.x - paint.x, placement.bounds.y - paint.y,
                          placement.bounds.width, placement.bounds.height};
    if (plan.window_geometry.x < 0 || plan.window_geometry.y < 0 ||
        plan.window_geometry.x + plan.window_geometry.width > paint.width ||
        plan.window_geometry.y + plan.window_geometry.height > paint.height) {
        throw std::invalid_argument("Popup native window geometry exceeds paint buffer");
    }
    plan.font = font;
    // Dialog geometry is already resolved and has not been modified here.
    // Keep that immutable parent-space value while translating the local copy.
    auto resolved_layout =
        dialog ? request.source->snapshot : std::make_shared<const SceneSnapshot>(snapshot);
    TranslateSubtree(snapshot, request.active_node, plan.surface_origin);
    snapshot.root = request.active_node;
    popup.parent = {};

    const contracts::LogicalSize viewport{paint.width, paint.height};
    plan.input_snapshot = PreparePopupInput(snapshot, *request.source, viewport);
    plan.input_regions = PreparePopupInputRegions(snapshot, request.active_node, viewport);
    plan.effect_regions = PreparePopupEffects(snapshot, request.active_node, viewport);
    auto tree = RenderTreeBuilder::Build(snapshot);
    // Reuse only the drawing memo, whose entries compare complete primitive
    // values. Local layout/control projection does not advance Scene revisions,
    // so those revisions alone must never authorize RenderNode reuse here.
    if (previous && previous->paint_state && previous->values.request.scene == request.scene &&
        previous->values.request.popup_token == request.popup_token &&
        previous->values.request.active_node == request.active_node &&
        previous->values.request.kind == request.kind &&
        previous->configure.configure_generation == configure.configure_generation &&
        previous->configure.parent_configure_generation == configure.parent_configure_generation) {
        tree.paint_state = previous->paint_state;
    }
    auto list = DisplayListBuilder::Build(tree, request.source->window, font,
                                          configure.configure_generation);
    contracts::ValidateDisplayList(list);
    plan.display_list = std::make_shared<const contracts::DisplayList>(std::move(list));
    auto prepared = std::make_shared<PopupSurfacePrepared>();
    prepared->values = plan;
    prepared->configure = configure;
    prepared->layout = std::move(resolved_layout);
    prepared->layout_reused = layout_reused;
    prepared->paint_state = std::move(tree.paint_state);
    plan.prepared = std::move(prepared);
    return plan;
}
} // namespace prism::runtime
