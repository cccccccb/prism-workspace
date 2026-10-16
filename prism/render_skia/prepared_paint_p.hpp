#pragma once
#include "paint_replay_p.hpp"
#include "paint_replay_plan_p.hpp"
#include "prism/contracts/paint_content.hpp"
#include <memory>

namespace prism::render_skia::detail {
class ResourceTable;

// The source must outlive this resource-specific preparation. Native frame
// owners retain shared immutable sources; borrowed synchronous callers rebuild.
struct PreparedPaint {
    explicit PreparedPaint(const contracts::DisplayList &list) : commands(list)
    {
    }

    contracts::PaintCommandView commands;
    std::vector<std::optional<SkRect>> opacity_hints;
    std::vector<PaintReplayRange> ranges;
    // Repeated instances refer to the same immutable command. Keys borrow the
    // source above; blobs own their Skia font and positioned glyph storage.
    PreparedText text;
};

std::unique_ptr<PreparedPaint> PreparePaint(const contracts::DisplayList &, const ResourceTable &);
} // namespace prism::render_skia::detail
