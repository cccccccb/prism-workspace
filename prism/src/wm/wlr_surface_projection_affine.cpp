#include "wlr_surface_projection_p.hpp"

namespace prism::wm {
namespace {
// Match the covered pixel centers, not the rounded geometric bounding box.
// Near half-pixel boundaries the original float shader's edge rule is ambiguous;
// retain its rasterization instead of guessing a different coverage rule.
bool StableEdge(double edge)
{
    return std::isfinite(edge) && std::abs(edge) < 1e8 &&
           std::abs(edge - (std::floor(edge) + .5)) > .002;
}
} // namespace

bool SurfaceProjection::Impl::PresentAffine(const contracts::ProjectiveTransform &transform)
{
    const auto &m = transform.values;
    if (!source || !source->buffer || !proxy || m[1] != 0 || m[3] != 0 || m[6] != 0 || m[7] != 0 ||
        m[8] != 1 || !std::isfinite(m[0]) || !std::isfinite(m[4]) || m[0] <= 0 || m[4] <= 0) {
        return false;
    }
    const auto mapped = contracts::MapProjectiveBounds(transform, source_bounds);
    if (!mapped || !projection_detail::Bounded(*mapped)) {
        return false;
    }
    const double right = mapped->x + mapped->width;
    const double bottom = mapped->y + mapped->height;
    if (!StableEdge(mapped->x) || !StableEdge(mapped->y) || !StableEdge(right) ||
        !StableEdge(bottom)) {
        return false;
    }

    const int x = int(std::ceil(mapped->x - .5));
    const int y = int(std::ceil(mapped->y - .5));
    const int width = int(std::ceil(right - .5)) - x;
    const int height = int(std::ceil(bottom - .5)) - y;
    if (width <= 0 || height <= 0) {
        return false;
    }
    // Floating crop preserves the original pixel-center sampling under subpixel
    // translation/scaling and physical HiDPI density. Group targets have exact dimensions.
    const wlr_fbox crop{((x - mapped->x) / m[0]) * source_scale,
                        ((y - mapped->y) / m[4]) * source_scale, (width / m[0]) * source_scale,
                        (height / m[4]) * source_scale};
    // The public render-pass contract requires the entire source box inside
    // the texture, even when out-of-range edges contain no sampled centers.
    // Clamping the crop would change the mapping, so use Project in that case.
    if (crop.x < 0 || crop.y < 0 || crop.x + crop.width > source->buffer->width ||
        crop.y + crop.height > source->buffer->height) {
        return false;
    }
    int parent_x{}, parent_y{};
    projection_detail::GlobalPosition(&proxy->node.parent->node, parent_x, parent_y);
    wlr_scene_node_set_position(&proxy->node, x - parent_x, y - parent_y);
    wlr_scene_buffer_set_source_box(proxy, &crop);
    wlr_scene_buffer_set_dest_size(proxy, width, height);
    wlr_scene_buffer_set_opacity(proxy, candidate.plane.opacity);
    wlr_scene_buffer_set_buffer(proxy, source->buffer);
    result.reset();
    return true;
}
} // namespace prism::wm
