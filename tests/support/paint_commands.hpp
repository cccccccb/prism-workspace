#pragma once

#include "prism/contracts/paint_content.hpp"
#include <optional>
#include <utility>

namespace prism::tests {
// Assertion/mutation fixtures only. Production always consumes the reference
// view; these test copies keep old primitive-level assertions independent of
// the producer's content partitioning.
inline std::vector<contracts::DrawCommand>
ExpandedPaintCommands(std::span<const contracts::DrawCommand> commands)
{
    const contracts::PaintCommandView view(commands);
    std::vector<contracts::DrawCommand> result;
    result.reserve(view.Commands().size());
    for (const auto *command : view.Commands()) {
        result.push_back(*command);
    }
    return result;
}

inline contracts::DisplayList ExpandedPaintList(contracts::DisplayList list)
{
    list.commands = ExpandedPaintCommands(list.commands);
    return list;
}

inline std::optional<contracts::DisplayList>
ExpandedPaintList(std::optional<contracts::DisplayList> list)
{
    if (list) {
        *list = ExpandedPaintList(std::move(*list));
    }
    return list;
}
} // namespace prism::tests
