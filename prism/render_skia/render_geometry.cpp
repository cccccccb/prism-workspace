#include "render_geometry_p.hpp"

#include "contour_renderer_p.hpp"
#include "icon_theme_loader.hpp"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkFont.h"
#include "include/core/SkMaskFilter.h"
#include "include/effects/SkGradientShader.h"
#include "resource_table_p.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace prism::render_skia::detail {
namespace {
constexpr double kPi = 3.14159265358979323846;

sk_sp<SkShader> BuildGradientShader(const contracts::Gradient &gradient, const SkRect &bounds)
{
    if (gradient.stops.size() < 2U || bounds.isEmpty()) {
        return nullptr;
    }

    std::array<SkColor, 8> colors{};
    std::array<SkScalar, 8> positions{};
    const int count = static_cast<int>(std::min<std::size_t>(gradient.stops.size(), 8U));
    for (int i = 0; i < count; ++i) {
        const auto &stop = gradient.stops[static_cast<std::size_t>(i)];
        colors[static_cast<std::size_t>(i)] = SkColorSetARGB(stop.a, stop.r, stop.g, stop.b);
        positions[static_cast<std::size_t>(i)] = static_cast<SkScalar>(stop.offset);
    }

    const SkScalar cx = bounds.centerX();
    const SkScalar cy = bounds.centerY();

    switch (gradient.kind) {
    case contracts::GradientKind::Linear: {
        // CSS-compatible angle: 0deg = bottom->top, 90deg = left->right, 180deg = top->bottom.
        const double rad = gradient.angle_deg * (kPi / 180.0);
        const double dx = std::sin(rad);
        const double dy = -std::cos(rad);
        const double half_len =
            0.5 * (std::abs(dx) * bounds.width() + std::abs(dy) * bounds.height());
        const SkPoint pts[2] = {
            SkPoint::Make(static_cast<SkScalar>(cx - dx * half_len),
                          static_cast<SkScalar>(cy - dy * half_len)),
            SkPoint::Make(static_cast<SkScalar>(cx + dx * half_len),
                          static_cast<SkScalar>(cy + dy * half_len)),
        };
        return SkGradientShader::MakeLinear(pts, colors.data(), positions.data(), count,
                                            SkTileMode::kClamp);
    }
    case contracts::GradientKind::Radial: {
        const SkScalar radius =
            static_cast<SkScalar>(std::max(1.0, 0.5 * std::hypot(bounds.width(), bounds.height())));
        return SkGradientShader::MakeRadial(SkPoint::Make(cx, cy), radius, colors.data(),
                                            positions.data(), count, SkTileMode::kClamp);
    }
    case contracts::GradientKind::Sweep: {
        SkMatrix local;
        local.setRotate(static_cast<SkScalar>(gradient.angle_deg - 90.0), cx, cy);
        return SkGradientShader::MakeSweep(cx, cy, colors.data(), positions.data(), count,
                                           SkTileMode::kClamp, 0.0f, 360.0f, 0, &local);
    }
    }
    return nullptr;
}

SkBlurStyle ToSkBlurStyle(contracts::ShadowStyle style, bool inset) noexcept
{
    if (!inset && style == contracts::ShadowStyle::Outer) {
        return kOuter_SkBlurStyle;
    }
    return kNormal_SkBlurStyle;
}
} // namespace

SkColor ToSkColor(contracts::Color color)
{
    return SkColorSetARGB(color.a, color.r, color.g, color.b);
}

SkPaint ColorPaint(contracts::Color color)
{
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(ToSkColor(color));
    return paint;
}

SkPaint FillPaint(contracts::Color fallback, const std::optional<contracts::Gradient> &gradient,
                  const SkRect &bounds)
{
    auto paint = ColorPaint(fallback);
    if (gradient) {
        if (auto shader = BuildGradientShader(*gradient, bounds)) {
            paint.setColor(SK_ColorWHITE);
            paint.setShader(std::move(shader));
        }
    }
    return paint;
}

SkPaint StrokePaint(const contracts::StrokeRoundedRect &rect)
{
    auto paint = FillPaint(rect.color, rect.gradient, ToSkRect(rect.bounds));
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(rect.width);
    return paint;
}

SkPaint ShadowPaint(const contracts::RoundedRectShadow &shadow, const SkRect &bounds)
{
    auto paint = FillPaint(shadow.color, shadow.gradient, bounds);
    if (shadow.blur > 0) {
        paint.setMaskFilter(SkMaskFilter::MakeBlur(ToSkBlurStyle(shadow.style, shadow.inset),
                                                   static_cast<SkScalar>(shadow.blur)));
    }
    return paint;
}

SkRect ToSkRect(contracts::LogicalRect rect)
{
    return SkRect::MakeXYWH(static_cast<SkScalar>(rect.x), static_cast<SkScalar>(rect.y),
                            static_cast<SkScalar>(rect.width), static_cast<SkScalar>(rect.height));
}

// The same SkPaint/SkFont configuration used by replay supplies ink bounds.
// Unknown bounds are never replaced with a guessed blur radius or text advance.
bool InkBounds(const contracts::DrawCommand &command, const detail::ResourceTable &resources,
               SkRect *ink)
{
    *ink = SkRect::MakeEmpty();
    const bool transparent = std::visit(
        [](const auto &value) {
            if constexpr (requires {
                              value.color.a;
                              value.gradient;
                          }) {
                return !value.gradient && value.color.a == 0;
            } else if constexpr (requires { value.color.a; }) {
                return value.color.a == 0;
            }
            return false;
        },
        command);
    if (transparent) {
        return true;
    }

    SkRect raw;
    SkPaint paint;
    if (const auto *rect = std::get_if<contracts::FillRect>(&command)) {
        raw = ToSkRect(rect->bounds);
        paint = FillPaint(rect->color, rect->gradient, raw);
    } else if (const auto *rect = std::get_if<contracts::FillRoundedRect>(&command)) {
        raw = ToSkRect(rect->bounds);
        paint = FillPaint(rect->color, rect->gradient, raw);
    } else if (const auto *rect = std::get_if<contracts::StrokeRoundedRect>(&command)) {
        raw = ToSkRect(rect->bounds);
        raw.inset(rect->width / 2, rect->width / 2);
        raw = raw.makeSorted(); // SkRRect normalizes the same inset geometry.
        paint = StrokePaint(*rect);
    } else if (const auto *shadow = std::get_if<contracts::RoundedRectShadow>(&command)) {
        raw = ToSkRect(shadow->bounds);
        if (shadow->inset) {
            // Replay clips the entire inverse shadow to this rounded rectangle.
            *ink = raw;
            return ink->isFinite();
        }
        raw.offset(static_cast<SkScalar>(shadow->offset_x),
                   static_cast<SkScalar>(shadow->offset_y));
        if (shadow->spread != 0.0) {
            raw.outset(static_cast<SkScalar>(shadow->spread),
                       static_cast<SkScalar>(shadow->spread));
            raw = raw.makeSorted();
        }
        paint = ShadowPaint(*shadow, raw);
    } else if (const auto *fill = std::get_if<contracts::FillContour>(&command)) {
        raw = ToSkRect(contracts::ContourBounds(fill->contour));
        paint = FillPaint(fill->color, fill->gradient, raw);
    } else if (const auto *stroke = std::get_if<contracts::StrokeContour>(&command)) {
        if (stroke->width > 0) {
            // Replay clips the doubled centered stroke to the canonical contour.
            *ink = ToSkRect(contracts::ContourBounds(stroke->contour));
        }
        return ink->isFinite();
    } else if (const auto *shadow = std::get_if<contracts::ContourShadow>(&command)) {
        raw = ToSkRect(contracts::ContourBounds(shadow->contour));
        if (shadow->inset) {
            *ink = raw;
            return ink->isFinite();
        }
        raw.offset(static_cast<SkScalar>(shadow->offset_x),
                   static_cast<SkScalar>(shadow->offset_y));
        if (shadow->spread != 0.0) {
            raw.outset(static_cast<SkScalar>(shadow->spread),
                       static_cast<SkScalar>(shadow->spread));
            raw = raw.makeSorted();
        }
        paint = ContourShadowPaint(*shadow);
    } else if (const auto *icon = std::get_if<contracts::DrawIcon>(&command)) {
        *ink = ToSkRect(icon->bounds);
        return ink->isFinite();
    } else if (const auto *image = std::get_if<contracts::DrawImage>(&command)) {
        *ink = ToSkRect(image->destination); // Also contains fitted image ink.
        return ink->isFinite();
    } else if (const auto *run = std::get_if<contracts::DrawGlyphRun>(&command)) {
        const SkFont font(resources.Font(run->font), static_cast<SkScalar>(run->font_size));
        const auto text_paint = ColorPaint(run->color);
        std::vector<SkGlyphID> ids;
        std::vector<SkRect> bounds(run->glyphs.size());
        ids.reserve(run->glyphs.size());
        for (const auto &glyph : run->glyphs) {
            ids.push_back(static_cast<SkGlyphID>(glyph.glyph_index));
        }
        if (ids.empty()) {
            return true;
        }
        font.getBounds(ids.data(), static_cast<int>(ids.size()), bounds.data(), &text_paint);
        for (std::size_t i = 0; i < bounds.size(); ++i) {
            bounds[i].offset(static_cast<SkScalar>(run->glyphs[i].origin.x),
                             static_cast<SkScalar>(run->glyphs[i].origin.y));
            if (!bounds[i].isFinite()) {
                return false;
            }
            ink->join(bounds[i]);
        }
        return true;
    } else {
        return false;
    }
    if (!raw.isFinite() || !paint.canComputeFastBounds()) {
        return false;
    }
    SkRect storage;
    *ink = paint.computeFastBounds(raw, &storage);
    return ink->isFinite();
}

SkMatrix TransformMatrix(const contracts::PushTransform &transform)
{
    const auto &values = transform.values;
    SkMatrix matrix;
    matrix.setAll(values[0], values[1], values[2], values[3], values[4], values[5], 0, 0, 1);
    return matrix;
}

SkMatrix TransformMatrix(const contracts::PushProjectiveTransform &transform)
{
    const auto &m = transform.matrix.values;
    SkMatrix matrix;
    matrix.setAll(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);
    return matrix;
}

bool MapDeviceBounds(const SkMatrix &matrix, const SkRect &local, SkRect *device)
{
    if (!matrix.isFinite() || !local.isFinite()) {
        return false;
    }
    if (!matrix.hasPerspective()) {
        *device = matrix.mapRect(local);
        return device->isFinite();
    }

    contracts::ProjectiveTransform transform;
    for (std::size_t i = 0; i < transform.values.size(); ++i) {
        transform.values[i] = matrix[i];
    }
    const auto mapped = contracts::MapProjectiveBounds(
        transform, {local.x(), local.y(), local.width(), local.height()});
    if (!mapped) {
        return false;
    }
    *device = ToSkRect(*mapped);
    return device->isFinite();
}

bool DeviceInkBounds(const contracts::DrawCommand &command, const ResourceTable &resources,
                     const SkMatrix &matrix, SkRect *ink)
{
    SkRect local;
    if (!InkBounds(command, resources, &local)) {
        return false;
    }
    if (local.isEmpty()) {
        *ink = SkRect::MakeEmpty();
        return true;
    }
    if (!MapDeviceBounds(matrix, local, ink)) {
        return false;
    }

    SkRect raw;
    bool outer_blur = false;
    if (const auto *shadow = std::get_if<contracts::RoundedRectShadow>(&command);
        shadow && !shadow->inset && shadow->blur > 0) {
        raw = ToSkRect(shadow->bounds);
        raw.offset(static_cast<SkScalar>(shadow->offset_x),
                   static_cast<SkScalar>(shadow->offset_y));
        if (shadow->spread != 0.0) {
            raw.outset(static_cast<SkScalar>(shadow->spread),
                       static_cast<SkScalar>(shadow->spread));
            raw = raw.makeSorted();
        }
        outer_blur = true;
    } else if (const auto *shadow = std::get_if<contracts::ContourShadow>(&command);
               shadow && !shadow->inset && shadow->blur > 0) {
        raw = ToSkRect(contracts::ContourBounds(shadow->contour));
        raw.offset(static_cast<SkScalar>(shadow->offset_x),
                   static_cast<SkScalar>(shadow->offset_y));
        if (shadow->spread != 0.0) {
            raw.outset(static_cast<SkScalar>(shadow->spread),
                       static_cast<SkScalar>(shadow->spread));
            raw = raw.makeSorted();
        }
        outer_blur = true;
    }
    if (outer_blur) {
        // Skia's mask blur maps sigma radially. Mapping the local expanded
        // rectangle alone can underestimate the smaller axis of a nonuniform
        // scale. Derive the margin from the same paint, then bound its device
        // radius by the matrix's maximum scale; no guessed blur cutoff.
        const auto margin = std::max({raw.left() - local.left(), raw.top() - local.top(),
                                      local.right() - raw.right(), local.bottom() - raw.bottom()});
        const auto scale = matrix.getMaxScale();
        if (!std::isfinite(scale) || scale < 0 || !std::isfinite(margin * scale)) {
            return false;
        }
        raw = matrix.mapRect(raw);
        raw.outset(margin * scale, margin * scale);
        ink->join(raw);
    }
    return ink->isFinite();
}

SkRect HardClipBounds(contracts::LogicalRect bounds, const SkMatrix &matrix)
{
    auto result = matrix.mapRect(ToSkRect(bounds));
    if (matrix.rectStaysRect() && !result.isEmpty()) {
        SkIRect pixels;
        result.roundOut(&pixels);
        result = SkRect::Make(pixels);
    }
    return result;
}
} // namespace prism::render_skia::detail
