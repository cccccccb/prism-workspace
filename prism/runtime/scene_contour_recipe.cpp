#include "prism/runtime/theme_tokens.hpp"
#include "scene_contour_p.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace prism::runtime {
namespace {
bool ValidTokenName(const std::string &name)
{
    return !name.empty() && name.size() <= 64 &&
           std::all_of(name.begin(), name.end(), [](unsigned char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == '_' || c == '-';
           });
}

double ResolveNumber(const ContourNumber &number, const contracts::ThemeSnapshot *theme)
{
    if (const auto *literal = std::get_if<double>(&number)) {
        return *literal;
    }
    const auto &name = std::get<ContourThemeNumber>(number).name;
    if (!theme || !ValidTokenName(name)) {
        throw std::invalid_argument("Contour recipe requires a valid Number theme token: " + name);
    }
    const auto token = ResolveThemeToken(*theme, name);
    const auto *value = token ? std::get_if<double>(&*token) : nullptr;
    if (!value) {
        throw std::invalid_argument("Missing or non-number Contour recipe token: " + name);
    }
    return *value;
}

double ResolveBoundedNumber(const ContourNumber &number, const contracts::ThemeSnapshot *theme,
                            const ContourNumberBounds &bounds)
{
    const double value = ResolveNumber(number, theme);
    if (!std::isfinite(bounds.minimum) || !std::isfinite(bounds.maximum) ||
        bounds.minimum > bounds.maximum || !std::isfinite(value) || value < bounds.minimum ||
        value > bounds.maximum || (!bounds.allow_zero && value == 0)) {
        throw std::invalid_argument("Contour recipe value exceeds registered number bounds");
    }
    return value;
}

bool ShapeContains(const SnapshotNode &node, contracts::LogicalPoint point)
{
    return node.contour ? contracts::ContourContains(*node.contour, point)
                        : contracts::RoundedRegionContains(point, {node.bounds, node.style.radius});
}

bool VisibleAnchorPoint(const SceneSnapshot &snapshot, contracts::NodeId anchor,
                        contracts::LogicalPoint point)
{
    const auto *node = &snapshot.Get(anchor);
    if (!node->style.visible || !ShapeContains(*node, point)) {
        return false;
    }
    while (node->parent) {
        node = &snapshot.Get(node->parent);
        if (!node->style.visible) {
            return false;
        }
        if ((node->style.ClipsContent() || node->kind == Kind::ScrollView) &&
            !ShapeContains(*node, point)) {
            return false;
        }
    }
    return true;
}

contracts::PanelContourRequest Request(const SceneSnapshot &snapshot, const SnapshotNode &node)
{
    contracts::PanelContourRequest request{{node.bounds.width, node.bounds.height},
                                           *node.contour_spec};
    const auto &placement = node.popup_placement;
    if (!placement ||
        (placement->side != PopupSide::Below && placement->side != PopupSide::Above)) {
        return request;
    }
    const auto &anchor = placement->effective_anchor;
    const double anchor_left = anchor.x - node.bounds.x;
    const auto center =
        contracts::PanelAttachmentCenter(request.body, request.spec, anchor_left + anchor.width / 2,
                                         anchor_left, anchor_left + anchor.width);
    if (!center || !node.popup_anchor ||
        !VisibleAnchorPoint(snapshot, node.popup_anchor,
                            {node.bounds.x + *center, anchor.y + anchor.height / 2})) {
        return request;
    }

    request.center = *center;
    request.edge = placement->side == PopupSide::Below ? contracts::PanelAttachmentEdge::Top
                                                       : contracts::PanelAttachmentEdge::Bottom;
    return request;
}
} // namespace

contracts::PanelContourSpec ResolveContourRecipe(const AttachedPanelRecipe &recipe,
                                                 const contracts::ThemeSnapshot *theme)
{
    if (recipe.fallback != ContourFallback::Detached) {
        throw std::invalid_argument("Unsupported Contour recipe fallback");
    }
    contracts::PanelContourSpec spec{
        ResolveBoundedNumber(recipe.radius, theme, recipe.radius_bounds),
        ResolveBoundedNumber(recipe.neck_width, theme, recipe.neck_width_bounds),
        ResolveBoundedNumber(recipe.neck_height, theme, recipe.neck_height_bounds),
        recipe.neck_shape};
    contracts::ValidatePanelContourSpec(spec);
    return spec;
}

void PrepareAttachedPanelContour(SceneSnapshot &snapshot, SnapshotNode &node)
{
    if (!node.id || !node.contour_spec || !node.style.visible || node.bounds.width <= 0 ||
        node.bounds.height <= 0) {
        return;
    }
    const auto request = Request(snapshot, node);
    if (!node.contour_prepared || node.contour_request != request) {
        node.contour_prepared =
            std::make_shared<const contracts::Contour>(contracts::PreparePanelContour(request));
        node.contour_request = request;
    }
    node.contour =
        PlaceSceneContour(*node.contour_prepared, {node.bounds.x, node.bounds.y}, node.contour);
}

void PrepareAttachedPanelContours(SceneSnapshot &snapshot)
{
    for (auto &node : snapshot.nodes) {
        PrepareAttachedPanelContour(snapshot, node);
    }
}
} // namespace prism::runtime
