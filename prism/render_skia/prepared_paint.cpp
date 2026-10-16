#include "opacity_layers_p.hpp"
#include "prepared_paint_p.hpp"
#include "prism/contracts/display_list_validation.hpp"
#include "resource_table_p.hpp"

namespace prism::render_skia::detail {
std::unique_ptr<PreparedPaint> PreparePaint(const contracts::DisplayList &list,
                                            const ResourceTable &resources)
{
    if (!list.window || !resources.HasFont(contracts::ResourceId{1})) {
        return {};
    }
    try {
        auto prepared = std::make_unique<PreparedPaint>(list);
        contracts::ValidatePaintCommands(prepared->commands);
        for (const auto *command : prepared->commands.Commands()) {
            if (const auto *image = std::get_if<contracts::DrawImage>(command);
                image && (!image->image || !resources.HasImage(image->image))) {
                return {};
            }
            if (const auto *run = std::get_if<contracts::DrawGlyphRun>(command);
                run && (!run->font || !resources.HasFont(run->font))) {
                return {};
            }
        }

        prepared->opacity_hints =
            OpacityLayerHints(prepared->commands.Commands(), resources, SkMatrix::I());
        prepared->ranges = PlanPaintReplay(prepared->commands.Commands(), resources);
        return prepared;
    } catch (...) {
        return {};
    }
}
} // namespace prism::render_skia::detail
