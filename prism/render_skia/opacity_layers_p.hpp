#pragma once
#include "include/core/SkRect.h"
#include "prism/contracts/display_list.hpp"
#include <optional>
#include <vector>

namespace prism::render_skia::detail {
class ResourceTable;

// One ink hint in each PushOpacity's entry coordinate space, in command order.
// Inside-group transforms and nested opacity ink are included; clips never
// narrow a hint. A safe outer projective prefix is allowed without inverting a
// projected ink AABB. Unknown resources/bounds, singular transforms, unsafe
// projective w or unsupported perspective blur keep the unbounded fallback.
// Device AA margins are preserved even under an outer downscale. An empty
// vector means every group is opaque/transparent and no layer is needed.
std::vector<std::optional<SkRect>> OpacityLayerHints(const contracts::DisplayList &list,
                                                     const ResourceTable &resources);
} // namespace prism::render_skia::detail
