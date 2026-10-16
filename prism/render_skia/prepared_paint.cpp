#include "include/core/SkFont.h"
#include "opacity_layers_p.hpp"
#include "prepared_paint_p.hpp"
#include "prism/contracts/display_list_validation.hpp"
#include "resource_table_p.hpp"

namespace prism::render_skia::detail {
namespace {
sk_sp<SkTextBlob> PrepareText(const contracts::DrawGlyphRun &run, const ResourceTable &resources)
{
    if (run.glyphs.empty()) {
        return {};
    }
    const SkFont font(resources.Font(run.font), static_cast<SkScalar>(run.font_size));
    SkTextBlobBuilder builder;
    const auto &buffer = builder.allocRunPos(font, static_cast<int>(run.glyphs.size()));
    for (std::size_t i = 0; i < run.glyphs.size(); ++i) {
        const auto &glyph = run.glyphs[i];
        buffer.glyphs[i] = static_cast<SkGlyphID>(glyph.glyph_index);
        buffer.points()[i] = SkPoint::Make(static_cast<SkScalar>(glyph.origin.x),
                                           static_cast<SkScalar>(glyph.origin.y));
    }
    return builder.make();
}
} // namespace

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
            if (const auto *run = std::get_if<contracts::DrawGlyphRun>(command)) {
                if (!run->font || !resources.HasFont(run->font)) {
                    return {};
                }
                if (!prepared->text.contains(run)) {
                    auto blob = PrepareText(*run, resources);
                    if (!blob && !run->glyphs.empty()) {
                        return {};
                    }
                    prepared->text.emplace(run, std::move(blob));
                }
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
