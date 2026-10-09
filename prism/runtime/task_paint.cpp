#include "prism/runtime/task_paint.hpp"

#include <cmath>
#include <stdexcept>

namespace prism::runtime {

bool MatchesTaskPaintEnvironment(const TaskPaintSource &source,
                                 const TaskPaintSource &current) noexcept
{
    return source.identity.task.owner && source.identity.task.request && source.identity.ui.owner &&
           source.identity.ui.generation && source.identity.cycle &&
           source.identity == current.identity && source.configure_count > 0 &&
           source.configure_count == current.configure_count && source.buffer_size.width > 0 &&
           source.buffer_size.height > 0 && source.buffer_size.width == current.buffer_size.width &&
           source.buffer_size.height == current.buffer_size.height && std::isfinite(source.scale) &&
           source.scale > 0 && source.scale == current.scale &&
           source.theme_generation == current.theme_generation &&
           source.resource_epoch == current.resource_epoch;
}

contracts::DisplayList ComposeTaskPaint(const contracts::DisplayList &body,
                                        const TaskPaintFragment &paint, double opacity)
{
    if (!std::isfinite(opacity) || opacity < 0 || opacity > 1) {
        throw std::invalid_argument("Task paint opacity must be finite and in [0,1]");
    }

    VisualPresentation presentation;
    presentation.opacity = opacity;
    return ComposeTaskPaint(body, paint, presentation);
}

contracts::DisplayList ComposeTaskPaint(const contracts::DisplayList &body,
                                        const TaskPaintFragment &paint,
                                        const VisualPresentation &presentation)
{
    ValidatePaintPresentation(presentation);

    auto result = body;
    const auto opacity = presentation.opacity;
    if (opacity == 0 || paint.commands.empty()) {
        return result;
    }
    result.commands.insert(result.commands.end(), paint.context_before.begin(),
                           paint.context_before.end());
    // Preserve the v1 group's command structure for opacity-only sources.
    const bool geometry = presentation.translate_x != 0 || presentation.translate_y != 0 ||
                          presentation.scale_x != 1 || presentation.scale_y != 1 ||
                          presentation.rotate_x_degrees != 0;
    const bool pushed =
        geometry && PushPaintPresentation(result.commands, paint.bounds, presentation);
    if (!geometry && opacity < 1) {
        result.commands.emplace_back(contracts::PushOpacity{opacity});
    }
    result.commands.insert(result.commands.end(), paint.commands.begin(), paint.commands.end());
    if (!geometry && opacity < 1) {
        result.commands.emplace_back(contracts::PopOpacity{});
    }
    PopPaintPresentation(result.commands, pushed);
    result.commands.insert(result.commands.end(), paint.context_after.begin(),
                           paint.context_after.end());
    return result;
}

} // namespace prism::runtime
