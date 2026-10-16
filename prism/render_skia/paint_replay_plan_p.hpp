#pragma once
#include "include/core/SkRect.h"
#include "prism/contracts/damage.hpp"
#include "prism/contracts/display_list.hpp"
#include <optional>
#include <span>
#include <vector>

namespace prism::render_skia::detail {
class ResourceTable;

struct PaintReplayRange {
    std::size_t end{};
    std::size_t opacity_count{};
    std::optional<SkRect> ink;
};

// Commands are validated and locally balanced. Bounds ignore clips rather than
// shrinking ink; unknown geometry keeps its entire enclosing scope executable.
std::vector<PaintReplayRange> PlanPaintReplay(std::span<const contracts::DrawCommand *const>,
                                              const ResourceTable &);
bool OutsideRepair(const PaintReplayRange &, const contracts::DamageRegion &);
} // namespace prism::render_skia::detail
