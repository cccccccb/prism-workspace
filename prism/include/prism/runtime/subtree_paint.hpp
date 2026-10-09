#pragma once

#include "prism/contracts/display_list.hpp"
#include "prism/runtime/presentation.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace prism::runtime {

// An owned drawing boundary, not offsets into a former whole-window list.
// The ancestor context stays outside the subtree's optional presentation.
struct SubtreePaint {
    contracts::LogicalRect bounds;
    std::vector<contracts::DrawCommand> context_before;
    std::vector<contracts::DrawCommand> commands;
    std::vector<contracts::DrawCommand> context_after;
};

inline void ValidatePaintPresentation(const VisualPresentation &value)
{
    if (!std::isfinite(value.translate_x) || !std::isfinite(value.translate_y) ||
        std::abs(value.translate_x) > 16384 || std::abs(value.translate_y) > 16384 ||
        !std::isfinite(value.scale_x) || value.scale_x <= 0 || value.scale_x > 4 ||
        !std::isfinite(value.scale_y) || value.scale_y <= 0 || value.scale_y > 4 ||
        !std::isfinite(value.origin_x) || value.origin_x < 0 || value.origin_x > 1 ||
        !std::isfinite(value.origin_y) || value.origin_y < 0 || value.origin_y > 1 ||
        !std::isfinite(value.opacity) || value.opacity < 0 || value.opacity > 1 ||
        !std::isfinite(value.rotate_x_degrees) || std::abs(value.rotate_x_degrees) > 45 ||
        !std::isfinite(value.perspective_distance) || value.perspective_distance < 256 ||
        value.perspective_distance > 8192) {
        throw std::invalid_argument("Invalid subtree presentation");
    }
}

inline contracts::DrawCommand PaintTransform(const contracts::LogicalRect &bounds,
                                             const VisualPresentation &value)
{
    const auto x = bounds.x + bounds.width * value.origin_x;
    const auto y = bounds.y + bounds.height * value.origin_y;
    if (value.rotate_x_degrees == 0) {
        return contracts::PushTransform{
            {value.scale_x, 0, value.translate_x + x * (1 - value.scale_x), 0, value.scale_y,
             value.translate_y + y * (1 - value.scale_y)}};
    }

    const auto angle = value.rotate_x_degrees * std::numbers::pi / 180;
    const auto q = -std::sin(angle) / value.perspective_distance;
    const auto c = std::cos(angle);
    const auto w = 1 - q * y;
    const auto pivot_x = x + value.translate_x;
    const auto pivot_y = y + value.translate_y;
    const contracts::ProjectiveTransform transform{
        {value.scale_x, pivot_x * q, pivot_x * w - value.scale_x * x, 0,
         value.scale_y * c + pivot_y * q, pivot_y * w - value.scale_y * c * y, 0, q, w}};
    if (!contracts::MapProjectiveBounds(transform, bounds)) {
        throw std::invalid_argument("Subtree projection crosses the front plane");
    }
    return contracts::PushProjectiveTransform{transform};
}

inline bool PushPaintPresentation(std::vector<contracts::DrawCommand> &commands,
                                  const contracts::LogicalRect &bounds,
                                  const VisualPresentation &value)
{
    // Origins alone have no effect at unit scale.
    if (value.translate_x == 0 && value.translate_y == 0 && value.scale_x == 1 &&
        value.scale_y == 1 && value.opacity == 1 && value.rotate_x_degrees == 0) {
        return false;
    }
    commands.emplace_back(PaintTransform(bounds, value));
    commands.emplace_back(contracts::PushOpacity{value.opacity});
    return true;
}

inline void PopPaintPresentation(std::vector<contracts::DrawCommand> &commands, bool pushed)
{
    if (pushed) {
        commands.emplace_back(contracts::PopOpacity{});
        commands.emplace_back(contracts::PopTransform{});
    }
}

} // namespace prism::runtime
