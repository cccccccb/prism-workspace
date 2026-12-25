#include "popup_surface_p.hpp"
#include "scene_p.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace prism::runtime {
namespace {
using Rect = contracts::LogicalRect;

void Extend(std::optional<Rect> &bounds, Rect next)
{
    if (!bounds) {
        bounds = next;
        return;
    }
    const double left = std::min(bounds->x, next.x);
    const double top = std::min(bounds->y, next.y);
    const double right = std::max(bounds->x + bounds->width, next.x + next.width);
    const double bottom = std::max(bounds->y + bounds->height, next.y + next.height);
    bounds = Rect{left, top, right - left, bottom - top};
}

Rect Intersect(Rect a, Rect b)
{
    const double left = std::max(a.x, b.x);
    const double top = std::max(a.y, b.y);
    const double right = std::min(a.x + a.width, b.x + b.width);
    const double bottom = std::min(a.y + a.height, b.y + b.height);
    return {left, top, std::max(0.0, right - left), std::max(0.0, bottom - top)};
}

void ExtendClipped(std::optional<Rect> &bounds, Rect next, const std::optional<Rect> &clip)
{
    if (clip) {
        next = Intersect(next, *clip);
    }
    if (next.width > 0 && next.height > 0) {
        Extend(bounds, next);
    }
}

void CollectBounds(const SceneSnapshot &snapshot, contracts::NodeId id, bool paint,
                   std::optional<Rect> clip, std::optional<Rect> &bounds)
{
    const auto &node = snapshot.Get(id);
    if (!node.style.visible || node.bounds.width <= 0 || node.bounds.height <= 0) {
        return;
    }

    const auto shape = node.contour ? contracts::ContourBounds(*node.contour) : node.bounds;
    if (DialogSurfaceNodeHasContent(node)) {
        ExtendClipped(bounds, shape, clip);
    }
    for (const auto &shadow : node.style.shadows) {
        if (!shadow.inset && shadow.Visible()) {
            ExtendClipped(bounds, shape, clip);
            if (paint) {
                const double pad = std::ceil(shadow.blur * 3 + std::max(0.0, shadow.spread)) + 4;
                ExtendClipped(bounds,
                              {shape.x + shadow.offset_x - pad, shape.y + shadow.offset_y - pad,
                               shape.width + 2 * pad, shape.height + 2 * pad},
                              clip);
            }
        }
    }
    const bool clipped = node.style.ClipsContent() || node.kind == Kind::ScrollView ||
                         node.kind == Kind::TextField || node.kind == Kind::TextArea ||
                         IsFloatingKind(node.kind);
    if (clipped) {
        clip = clip ? Intersect(*clip, shape) : shape;
    }
    for (auto child : node.children) {
        CollectBounds(snapshot, child, paint, clip, bounds);
    }
}

Rect RoundedBounds(const std::optional<Rect> &bounds, double padding)
{
    if (!bounds) {
        return {};
    }
    const double left = std::floor(bounds->x - padding);
    const double top = std::floor(bounds->y - padding);
    const double right = std::ceil(bounds->x + bounds->width + padding);
    const double bottom = std::ceil(bounds->y + bounds->height + padding);
    return {left, top, right - left, bottom - top};
}
} // namespace

std::uint64_t Scene::NativeSurfaceToken() const noexcept
{
    return owner_modal_ ? owner_modal_->surface_token : PopupToken();
}

contracts::NodeId Scene::NativeSurfaceRoot() const noexcept
{
    return owner_modal_ ? owner_modal_->root : active_popup_;
}

bool DialogSurfaceNodeHasContent(const SnapshotNode &node) noexcept
{
    return node.style.background.a || node.style.backdrop_blur > 0 ||
           (node.style.border_color.a && node.style.border_width > 0) || !node.shaped.Empty() ||
           !node.icon.empty() || (node.kind == Kind::Image && node.image_ready) ||
           node.kind == Kind::InteractionTarget || node.kind == Kind::TextField ||
           node.kind == Kind::TextArea || node.kind == Kind::ScrollView ||
           node.kind == Kind::Slider || node.kind == Kind::Checkbox || node.kind == Kind::Radio ||
           node.kind == Kind::Segment || node.kind == Kind::Toggle || node.kind == Kind::Progress;
}

contracts::LogicalRect DialogSurfaceBounds(const SceneSnapshot &snapshot, contracts::NodeId root)
{
    std::optional<Rect> bounds;
    CollectBounds(snapshot, root, false, {}, bounds);
    return RoundedBounds(bounds, 0);
}

contracts::LogicalRect DialogSurfacePaintBounds(const SceneSnapshot &snapshot,
                                                contracts::NodeId root)
{
    std::optional<Rect> bounds;
    CollectBounds(snapshot, root, true, {}, bounds);
    return RoundedBounds(bounds, 2);
}
} // namespace prism::runtime
