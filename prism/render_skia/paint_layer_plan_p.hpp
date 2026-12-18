#pragma once
#include "include/core/SkRect.h"
#include "prism/contracts/damage.hpp"
#include "prism/contracts/paint_content.hpp"
#include "prism/render_skia/paint_cache.hpp"
#include <optional>
#include <span>
#include <vector>

namespace prism::render_skia::detail {
class ResourceTable;

struct PaintLayerCandidate {
    const contracts::PaintInstance *instance{};
    std::vector<contracts::PaintScope> suffix;
    SkIRect bounds{};
    std::size_t first{}, last{}, opacity_count{}, draws{}, glyphs{};
    float opacity{};
    bool explicit_opaque_boundary{false};
};

// Candidates are existing opacity isolation boundaries, never arbitrary paint
// regrouping. Full ink ignores external clips, viewport and declared repair.
std::vector<PaintLayerCandidate> PlanPaintLayers(const contracts::PaintCommandView &,
                                                 std::span<const std::optional<SkRect>>,
                                                 const ResourceTable &, int width, int height,
                                                 const contracts::DamageRegion &,
                                                 const PaintCacheOptions &, PaintCacheStats &);
} // namespace prism::render_skia::detail
