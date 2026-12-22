#include "prism/runtime/popup.hpp"

#include <algorithm>
#include <cmath>

namespace prism::runtime {
namespace {

struct BoundsBox {
    double left{};
    double top{};
    double right{};
    double bottom{};
    double width{};
    double height{};
};

bool Positive(double value) noexcept
{
    return std::isfinite(value) && value > 0;
}

bool Nonnegative(double value) noexcept
{
    return std::isfinite(value) && value >= 0;
}

bool ValidRect(contracts::LogicalRect rect) noexcept
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) && Positive(rect.width) &&
           Positive(rect.height) && std::isfinite(rect.x + rect.width) &&
           std::isfinite(rect.y + rect.height);
}

double AlignAxis(double anchor_start, double anchor_size, double popup_size, double min_bound,
                 double max_bound, ui::PopupAnchorAlign align) noexcept
{
    double desired = anchor_start;
    switch (align) {
    case ui::PopupAnchorAlign::Center:
        desired = anchor_start + (anchor_size - popup_size) / 2.0;
        break;
    case ui::PopupAnchorAlign::End:
        desired = anchor_start + anchor_size - popup_size;
        break;
    case ui::PopupAnchorAlign::Start:
        break;
    }
    return std::clamp(desired, min_bound, max_bound - popup_size);
}

contracts::LogicalRect ClampAnchor(const contracts::LogicalRect &area,
                                   const contracts::LogicalRect &raw_anchor) noexcept
{
    const double x = std::max(area.x, raw_anchor.x);
    const double y = std::max(area.y, raw_anchor.y);
    const double w =
        std::max(0.0, std::min(area.x + area.width, raw_anchor.x + raw_anchor.width) - x);
    const double h =
        std::max(0.0, std::min(area.y + area.height, raw_anchor.y + raw_anchor.height) - y);
    return {x, y, w, h};
}

PopupPlacement PlaceCentered(const PopupPlacementRequest &request, const BoundsBox &box,
                             const contracts::LogicalRect &anchor) noexcept
{
    PopupPlacement result;
    result.effective_anchor = anchor;
    result.side = PopupSide::Center;
    result.bounds.width = std::min(box.width, request.desired.width);
    result.bounds.height = std::min(box.height, request.desired.height);
    result.bounds.x = box.left + (box.width - result.bounds.width) / 2.0;
    result.bounds.y = box.top + (box.height - result.bounds.height) / 2.0;
    result.width_constrained = result.bounds.width < request.desired.width;
    result.height_constrained = result.bounds.height < request.desired.height;
    return result;
}

PopupPlacement PlaceVertical(const PopupPlacementRequest &request, const BoundsBox &box,
                             const contracts::LogicalRect &anchor, bool prefer_above) noexcept
{
    const double below_start = std::min(box.bottom, anchor.y + anchor.height + request.gap);
    const double above_end = std::max(box.top, anchor.y - request.gap);
    const double below = std::max(0.0, box.bottom - below_start);
    const double above = std::max(0.0, above_end - box.top);

    PopupPlacement result;
    result.effective_anchor = anchor;
    result.bounds.width = std::min(box.width, request.desired.width);
    result.bounds.x = AlignAxis(anchor.x, anchor.width, result.bounds.width, box.left, box.right,
                                request.anchor_align);

    const double min_h = request.minimum_height > 0 ? request.minimum_height : 1.0;
    const double min_w = request.minimum_width > 0 ? request.minimum_width : 1.0;
    if (box.width < min_w || std::max(above, below) < min_h) {
        result.side = PopupSide::EdgePanel;
        result.bounds.x = box.left;
        result.bounds.width = box.width;
        result.bounds.height = std::min(box.height, request.desired.height);
        result.bounds.y = box.bottom - result.bounds.height;
    } else {
        const bool use_above = prefer_above ? (above >= request.desired.height || above >= below)
                                            : (below < request.desired.height && above > below);
        result.side = use_above ? PopupSide::Above : PopupSide::Below;
        result.bounds.height = std::min(request.desired.height, use_above ? above : below);
        result.bounds.y = use_above ? (above_end - result.bounds.height) : below_start;
    }

    result.width_constrained = result.bounds.width < request.desired.width;
    result.height_constrained = result.bounds.height < request.desired.height;
    return result;
}

PopupPlacement PlaceHorizontal(const PopupPlacementRequest &request, const BoundsBox &box,
                               const contracts::LogicalRect &anchor, bool prefer_left) noexcept
{
    const double right_start = std::min(box.right, anchor.x + anchor.width + request.gap);
    const double left_end = std::max(box.left, anchor.x - request.gap);
    const double right_space = std::max(0.0, box.right - right_start);
    const double left_space = std::max(0.0, left_end - box.left);

    PopupPlacement result;
    result.effective_anchor = anchor;
    result.bounds.height = std::min(box.height, request.desired.height);
    result.bounds.y = AlignAxis(anchor.y, anchor.height, result.bounds.height, box.top, box.bottom,
                                request.anchor_align);

    const double min_w = request.minimum_width > 0 ? request.minimum_width : 1.0;
    const double min_h = request.minimum_height > 0 ? request.minimum_height : 1.0;
    if (box.height < min_h || std::max(left_space, right_space) < min_w) {
        return PlaceVertical(request, box, anchor, /*prefer_above=*/false);
    }

    const bool use_left = prefer_left
                              ? (left_space >= request.desired.width || left_space >= right_space)
                              : (right_space < request.desired.width && left_space > right_space);
    result.side = use_left ? PopupSide::Left : PopupSide::Right;
    result.bounds.width = std::min(request.desired.width, use_left ? left_space : right_space);
    result.bounds.x = use_left ? (left_end - result.bounds.width) : right_start;
    result.width_constrained = result.bounds.width < request.desired.width;
    result.height_constrained = result.bounds.height < request.desired.height;
    return result;
}

} // namespace

std::optional<PopupPlacement> PlacePopup(const PopupPlacementRequest &request) noexcept
{
    if (!ValidRect(request.available) || !ValidRect(request.anchor) ||
        !Positive(request.desired.width) || !Positive(request.desired.height) ||
        !Nonnegative(request.minimum_width) || !Nonnegative(request.minimum_height) ||
        request.minimum_width > request.desired.width ||
        request.minimum_height > request.desired.height || !Nonnegative(request.margin) ||
        !Nonnegative(request.gap)) {
        return std::nullopt;
    }

    const auto &area = request.available;
    const double width = area.width - 2.0 * request.margin;
    const double height = area.height - 2.0 * request.margin;
    if (!Positive(width) || !Positive(height)) {
        return std::nullopt;
    }

    const BoundsBox box{area.x + request.margin,
                        area.y + request.margin,
                        area.x + request.margin + width,
                        area.y + request.margin + height,
                        width,
                        height};

    if (request.preferred_placement == ui::PopupPlacement::Center) {
        return PlaceCentered(request, box, ClampAnchor(area, request.anchor));
    }

    const contracts::LogicalRect anchor = ClampAnchor(area, request.anchor);
    if (anchor.width <= 0 || anchor.height <= 0 || anchor.x >= box.right ||
        anchor.x + anchor.width <= box.left || anchor.y >= box.bottom ||
        anchor.y + anchor.height <= box.top) {
        return std::nullopt;
    }

    switch (request.preferred_placement) {
    case ui::PopupPlacement::Above:
        return PlaceVertical(request, box, anchor, /*prefer_above=*/true);
    case ui::PopupPlacement::Left:
        return PlaceHorizontal(request, box, anchor, /*prefer_left=*/true);
    case ui::PopupPlacement::Right:
        return PlaceHorizontal(request, box, anchor, /*prefer_left=*/false);
    case ui::PopupPlacement::Center:
        return PlaceCentered(request, box, anchor);
    case ui::PopupPlacement::AtCursor: {
        // Cursor menus prefer below-start, flipping above or left smoothly near viewport edges.
        PopupPlacement placed = PlaceVertical(request, box, anchor, /*prefer_above=*/false);
        if (placed.bounds.x + placed.bounds.width > box.right) {
            placed.bounds.x = std::max(box.left, anchor.x - placed.bounds.width);
        }
        return placed;
    }
    case ui::PopupPlacement::Below:
    case ui::PopupPlacement::Auto:
        break;
    }

    return PlaceVertical(request, box, anchor, /*prefer_above=*/false);
}

} // namespace prism::runtime
