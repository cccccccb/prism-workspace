#include "paint_replay_p.hpp"

#include "contour_renderer_p.hpp"
#include "image_provider_p.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRegion.h"
#include "render_geometry_p.hpp"
#include "resource_table_p.hpp"
#include "vector_icons.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace prism::render_skia::detail {
void ReplayPaintCommands(std::span<const contracts::DrawCommand *const> commands, SkCanvas &canvas,
                         std::span<const std::optional<SkRect>> opacity_hints,
                         const ResourceTable &resources, const ImageProvider *images,
                         PaintLayerProvider *layers, std::span<const PaintReplayRange> ranges,
                         const contracts::DamageRegion &repair)
{
    std::size_t layer_index = 0;
    for (std::size_t index = 0; index < commands.size(); ++index) {
        if (!ranges.empty() && OutsideRepair(ranges[index], repair)) {
            layer_index += ranges[index].opacity_count;
            index = ranges[index].end - 1;
            continue;
        }
        if (layers) {
            if (const auto cached = layers->Draw(index, canvas)) {
                layer_index += cached->opacity_count;
                index = cached->last_command;
                continue;
            }
        }
        const auto &command = *commands[index];
        if (auto *rect = std::get_if<contracts::FillRect>(&command)) {
            auto paint = ColorPaint(rect->color);
            canvas.drawRect(ToSkRect(rect->bounds), paint);
        } else if (auto *rect = std::get_if<contracts::FillRoundedRect>(&command)) {
            auto paint = ColorPaint(rect->color);
            SkRRect rounded;
            rounded.setRectXY(ToSkRect(rect->bounds), static_cast<SkScalar>(rect->radius),
                              static_cast<SkScalar>(rect->radius));
            canvas.drawRRect(rounded, paint);
        } else if (auto *rect = std::get_if<contracts::StrokeRoundedRect>(&command)) {
            auto paint = StrokePaint(*rect);
            auto bounds = ToSkRect(rect->bounds);
            bounds.inset(rect->width / 2, rect->width / 2);
            SkRRect rounded;
            rounded.setRectXY(bounds, std::max(0.0, rect->radius - rect->width / 2),
                              std::max(0.0, rect->radius - rect->width / 2));
            canvas.drawRRect(rounded, paint);
        } else if (auto *shadow = std::get_if<contracts::RoundedRectShadow>(&command)) {
            auto paint = ShadowPaint(*shadow);
            auto bounds = ToSkRect(shadow->bounds);
            SkRRect rounded;
            rounded.setRectXY(bounds, shadow->radius, shadow->radius);
            if (shadow->inset) {
                canvas.save();
                canvas.clipRRect(rounded, true);
                SkPath outside;
                auto expanded = bounds;
                expanded.outset(3 * shadow->blur + std::abs(shadow->offset_y) + 4,
                                3 * shadow->blur + std::abs(shadow->offset_y) + 4);
                outside.addRect(expanded);
                bounds.offset(0, shadow->offset_y);
                rounded.setRectXY(bounds, shadow->radius, shadow->radius);
                outside.addRRect(rounded);
                outside.setFillType(SkPathFillType::kEvenOdd);
                canvas.drawPath(outside, paint);
                canvas.restore();
            } else {
                bounds.offset(0, shadow->offset_y);
                rounded.setRectXY(bounds, shadow->radius, shadow->radius);
                canvas.drawRRect(rounded, paint);
            }
        } else if (auto *icon = std::get_if<contracts::DrawIcon>(&command)) {
            ReplayIcon(&canvas, *icon);
        } else if (auto *fill = std::get_if<contracts::FillContour>(&command)) {
            detail::ReplayContour(&canvas, *fill);
        } else if (auto *stroke = std::get_if<contracts::StrokeContour>(&command)) {
            detail::ReplayContour(&canvas, *stroke);
        } else if (auto *shadow = std::get_if<contracts::ContourShadow>(&command)) {
            detail::ReplayContour(&canvas, *shadow);
        } else if (auto *run = std::get_if<contracts::DrawGlyphRun>(&command)) {
            SkFont font(resources.Font(run->font), static_cast<SkScalar>(run->font_size));
            auto paint = ColorPaint(run->color);
            std::vector<SkGlyphID> glyphs;
            std::vector<SkPoint> points;
            glyphs.reserve(run->glyphs.size());
            points.reserve(run->glyphs.size());
            for (const auto &glyph : run->glyphs) {
                glyphs.push_back(static_cast<SkGlyphID>(glyph.glyph_index));
                points.push_back(SkPoint::Make(static_cast<SkScalar>(glyph.origin.x),
                                               static_cast<SkScalar>(glyph.origin.y)));
            }
            if (!glyphs.empty()) {
                canvas.drawGlyphs(static_cast<int>(glyphs.size()), glyphs.data(), points.data(),
                                  SkPoint::Make(0, 0), font, paint);
            }
        } else if (auto *image = std::get_if<contracts::DrawImage>(&command)) {
            const auto *resource =
                images ? images->Find(image->image) : resources.Image(image->image);
            auto destination = ToSkRect(image->destination);
            if (destination.isEmpty()) {
                continue;
            }
            if (image->fit == contracts::ImageFit::Contain) {
                const double scale = std::min(destination.width() / resource->width(),
                                              destination.height() / resource->height());
                const auto width = resource->width() * scale, height = resource->height() * scale;
                destination = SkRect::MakeXYWH(
                    destination.x() + (destination.width() - width) / 2,
                    destination.y() + (destination.height() - height) / 2, width, height);
            }
            if (image->fit == contracts::ImageFit::Cover) {
                if (destination.width() == 0 || destination.height() == 0) {
                    continue;
                }
                const double scale = std::max(destination.width() / resource->width(),
                                              destination.height() / resource->height());
                const auto width = destination.width() / scale,
                           height = destination.height() / scale;
                const auto source =
                    SkRect::MakeXYWH((resource->width() - width) / 2,
                                     (resource->height() - height) / 2, width, height);
                canvas.drawImageRect(resource, source, destination,
                                     SkSamplingOptions(SkFilterMode::kLinear), nullptr,
                                     SkCanvas::kStrict_SrcRectConstraint);
            } else {
                canvas.drawImageRect(resource, destination,
                                     SkSamplingOptions(SkFilterMode::kLinear), nullptr);
            }
        } else if (auto *clip = std::get_if<contracts::PushClipRect>(&command)) {
            canvas.save();
            // A fractional non-AA rect can switch Ganesh coverage algorithms
            // when the repair clip narrows its remaining extent below 1px.
            // Rect-preserving transforms share outward device pixel coverage
            // in full and partial replay, including positive scale/translation.
            const auto &matrix = canvas.getTotalMatrix();
            if (matrix.rectStaysRect()) {
                const auto bounds = detail::HardClipBounds(clip->bounds, matrix);
                SkIRect pixels;
                bounds.roundOut(&pixels);
                canvas.clipRegion(SkRegion(pixels));
            } else {
                canvas.clipRect(ToSkRect(clip->bounds));
            }
        } else if (auto *clip = std::get_if<contracts::PushClipRoundedRect>(&command)) {
            canvas.save();
            SkRRect rounded;
            rounded.setRectXY(ToSkRect(clip->bounds), clip->radius, clip->radius);
            canvas.clipRRect(rounded, true);
        } else if (auto *clip = std::get_if<contracts::PushClipContour>(&command)) {
            detail::ReplayContourClip(&canvas, *clip);
        } else if (auto *transform = std::get_if<contracts::PushTransform>(&command)) {
            canvas.save();
            canvas.concat(detail::TransformMatrix(*transform));
        } else if (auto *transform = std::get_if<contracts::PushProjectiveTransform>(&command)) {
            canvas.save();
            canvas.concat(detail::TransformMatrix(*transform));
        } else if (auto *opacity = std::get_if<contracts::PushOpacity>(&command)) {
            if (opacity->opacity > 0 && opacity->opacity < 1) {
                const auto &hint = opacity_hints[layer_index];
                canvas.saveLayerAlphaf(hint ? &*hint : nullptr, opacity->opacity);
            } else {
                canvas.save();
                if (opacity->opacity == 0) {
                    canvas.clipRect(SkRect::MakeEmpty());
                }
            }
            ++layer_index;
        } else if (std::holds_alternative<contracts::PopClip>(command) ||
                   std::holds_alternative<contracts::PopTransform>(command) ||
                   std::holds_alternative<contracts::PopOpacity>(command)) {
            canvas.restore();
        }
    }
}
} // namespace prism::render_skia::detail
