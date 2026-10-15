#pragma once

#include "prism/contracts/display_list.hpp"
#include <span>

namespace prism::contracts {
class PaintCommandView;
// Backend-independent numeric, size and clip/transform structure validation.
// Throws std::invalid_argument with a structural diagnostic on invalid input.
// Font/image handle validity and registration belong to the resource owner.
void ValidateDisplayList(const DisplayList &list);
// The same numeric/structural contract for one locally balanced content range.
void ValidatePaintCommands(std::span<const DrawCommand> commands);
// Reuse a bounded structural expansion across validation and resource collection.
void ValidatePaintCommands(const PaintCommandView &commands);
} // namespace prism::contracts
