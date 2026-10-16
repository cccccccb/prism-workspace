#pragma once
#include "include/core/SkRect.h"
#include "paint_replay_plan_p.hpp"
#include "prism/contracts/display_list.hpp"
#include <cstddef>
#include <optional>
#include <span>

class SkCanvas;

namespace prism::render_skia::detail {
class ResourceTable;
class ImageProvider;

struct PaintLayerReplay {
    std::size_t last_command{};
    std::size_t opacity_count{};
};

class PaintLayerProvider {
public:
    virtual ~PaintLayerProvider() = default;
    virtual std::optional<PaintLayerReplay> Draw(std::size_t command, SkCanvas &) = 0;
};

// The caller validates resources/scopes and owns the input commands. This
// routine does not clear or repair-clip the destination. The optional provider
// may retain an existing native layer immediately before its PopOpacity.
void ReplayPaintCommands(std::span<const contracts::DrawCommand *const>, SkCanvas &,
                         std::span<const std::optional<SkRect>> opacity_hints,
                         const ResourceTable &, const ImageProvider *,
                         PaintLayerProvider *layers = nullptr,
                         std::span<const PaintReplayRange> ranges = {},
                         const contracts::DamageRegion &repair = contracts::DamageRegion::Full());
} // namespace prism::render_skia::detail
