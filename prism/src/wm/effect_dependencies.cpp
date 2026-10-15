#include "prism/wm/effect_dependencies.hpp"
#include <algorithm>
#include <cmath>

namespace prism::wm::effects {
bool IsFinite(const Rect &r)
{
    return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
           std::isfinite(r.height) && std::isfinite(r.x + r.width) && std::isfinite(r.y + r.height);
}

bool IsEmpty(const Rect &r)
{
    return r.width <= 0 || r.height <= 0;
}

bool Intersects(const Rect &a, const Rect &b)
{
    return IsFinite(a) && IsFinite(b) && !IsEmpty(a) && !IsEmpty(b) && a.x < b.x + b.width &&
           b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

Rect Intersection(const Rect &a, const Rect &b)
{
    if (!Intersects(a, b)) {
        return {};
    }
    const double x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::min(a.x + a.width, b.x + b.width) - x,
            std::min(a.y + a.height, b.y + b.height) - y};
}

Rect Union(const Rect &a, const Rect &b)
{
    if (IsEmpty(a)) {
        return b;
    }
    if (IsEmpty(b)) {
        return a;
    }
    const auto x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x,
            std::max(a.y + a.height, b.y + b.height) - y};
}

Rect MaterialDamage(const Rect &input, const Rect &output, double radius)
{
    if (!IsFinite(input) || !IsFinite(output) || !std::isfinite(radius) || radius < 0) {
        return output;
    }
    if (IsEmpty(input)) {
        return {};
    }
    // Each half-resolution blur reaches (radius/2)/6.46 * 3.230769
    // texels per axis, i.e. <= radius/2 logical pixels. Use a full radius
    // plus 16 logical pixels for capture raster rounding, bilinear support
    // in capture/H/V/material and odd-size ceil targets. This deliberately
    // overestimates support; geometry/style/mapping changes use full damage.
    const double halo = std::ceil(radius) + 16;
    const auto x = std::floor(input.x - halo), y = std::floor(input.y - halo);
    const Rect expanded{x, y, std::ceil(input.x + input.width + halo) - x,
                        std::ceil(input.y + input.height + halo) - y};
    return IsFinite(expanded) ? Intersection(expanded, output) : output;
}

namespace {
PixelRegion PixelBounds(double left, double top, double right, double bottom, int width, int height)
{
    const int x = int(std::clamp(std::floor(left), 0.0, double(width)));
    const int y = int(std::clamp(std::floor(top), 0.0, double(height)));
    const int r = int(std::clamp(std::ceil(right), double(x), double(width)));
    const int b = int(std::clamp(std::ceil(bottom), double(y), double(height)));
    return {x, y, r - x, b - y};
}

PixelRegion Expand(PixelRegion r, int x, int y, int width, int height)
{
    return PixelBounds(r.x - x, r.y - y, r.x + r.width + x, r.y + r.height + y, width, height);
}
} // namespace

std::optional<RepaintPlan> PlanRepaint(const Rect &damage, const Rect &output, double radius)
{
    if (!IsFinite(damage) || !IsFinite(output) || IsEmpty(damage) || IsEmpty(output) ||
        !std::isfinite(radius) || radius <= 0 || radius > 8192 || output.width > 8192 ||
        output.height > 8192 || output.width != std::floor(output.width) ||
        output.height != std::floor(output.height)) {
        return std::nullopt;
    }
    const int width = int(output.width), height = int(output.height);
    const int half_width = (width + 1) / 2, half_height = (height + 1) / 2;
    RepaintPlan plan;
    plan.material =
        PixelBounds(damage.x - output.x, damage.y - output.y, damage.x + damage.width - output.x,
                    damage.y + damage.height - output.y, width, height);
    const auto &m = plan.material;
    const auto full_material = std::uint64_t(width) * height;
    if (!m.Area() || m.Area() * 4 > full_material) {
        return std::nullopt;
    }
    // Material samples logical/2, including at odd result sizes. Two texels
    // conservatively cover linear filtering and raster/mediump coordinate error.
    plan.vertical = PixelBounds(m.x / 2.0 - 2, m.y / 2.0 - 2, (m.x + m.width) / 2.0 + 2,
                                (m.y + m.height) / 2.0 + 2, half_width, half_height);
    // Blur is passed radius/2. Farthest tap is 3.230769 / 6.46 of that,
    // i.e. radius/4 half-resolution texels. At the maximum 4096-texel
    // target, mediump interpolation/tap rounding can cross several texels on
    // either axis, including the axis with zero step. Keep eight on both axes.
    constexpr int filtering_guard = 8;
    const int halo = int(std::ceil(radius / 4)) + filtering_guard;
    plan.horizontal = Expand(plan.vertical, filtering_guard, halo, half_width, half_height);
    plan.capture = Expand(plan.horizontal, halo, filtering_guard, half_width, half_height);
    const auto work =
        m.Area() + plan.vertical.Area() + plan.horizontal.Area() + plan.capture.Area();
    const auto full_work = full_material + 3 * std::uint64_t(half_width) * half_height;
    return work * 2 <= full_work ? std::optional{plan} : std::nullopt;
}

Rect CaptureFootprint(double x, double y, int width, int height, double guard)
{
    if (width <= 0 || height <= 0 || !std::isfinite(guard) || guard < 0) {
        return {};
    }
    Rect result{x - guard, y - guard, 2.0 * std::ceil(width / 2.0) + 2 * guard,
                2.0 * std::ceil(height / 2.0) + 2 * guard};
    return IsFinite(result) ? result : Rect{};
}

std::optional<Rect> MapRect(const Rect &r, const Rect &source, const Rect &destination)
{
    if (!IsFinite(r) || !IsFinite(source) || !IsFinite(destination) || IsEmpty(source) ||
        IsEmpty(destination)) {
        return std::nullopt;
    }
    const auto clipped = Intersection(r, source);
    if (IsEmpty(clipped)) {
        return Rect{};
    }
    const double sx = destination.width / source.width, sy = destination.height / source.height;
    const Rect result{destination.x + (clipped.x - source.x) * sx,
                      destination.y + (clipped.y - source.y) * sy, clipped.width * sx,
                      clipped.height * sy};
    return IsFinite(result) ? std::optional<Rect>{result} : std::nullopt;
}

bool DamageHistory::Record(std::span<const Rect> damage, std::uint64_t epoch, bool full)
{
    Entry candidate;
    candidate.mapping_epoch = epoch;
    candidate.full = full;
    bool merged = false;
    auto unite = [](const Rect &a, const Rect &b) {
        const double x = std::min(a.x, b.x), y = std::min(a.y, b.y);
        return Rect{x, y, std::max(a.x + a.width, b.x + b.width) - x,
                    std::max(a.y + a.height, b.y + b.height) - y};
    };
    if (!full) {
        for (const auto &rect : damage) {
            if (!IsFinite(rect)) {
                candidate.full = true;
                candidate.count = 0;
                break;
            }
            if (IsEmpty(rect)) {
                continue;
            }
            if (!merged && candidate.count < kMaxRectangles) {
                candidate.rectangles[candidate.count++] = rect;
                continue;
            }
            if (!merged) {
                for (std::size_t i = 1; i < candidate.count; ++i) {
                    candidate.rectangles[0] =
                        unite(candidate.rectangles[0], candidate.rectangles[i]);
                }
                candidate.count = 1;
                merged = true;
            }
            candidate.rectangles[0] = unite(candidate.rectangles[0], rect);
            if (!IsFinite(candidate.rectangles[0])) {
                candidate.full = true;
                candidate.count = 0;
                break;
            }
        }
    }
    if (!candidate.full && !candidate.count) {
        return false;
    }
    candidate.revision = ++revision_;
    entries_[next_] = candidate;
    next_ = (next_ + 1) % kHistoryLength;
    count_ = std::min(count_ + 1, kHistoryLength);
    return true;
}

DamageHistory::QueryResult DamageHistory::Since(std::uint64_t observed, const Rect &query,
                                                std::uint64_t epoch) const
{
    if (observed > revision_ || !IsFinite(query)) {
        return {true, true, query};
    }
    if (observed == revision_ || IsEmpty(query)) {
        return {};
    }
    const auto oldest = (next_ + kHistoryLength - count_) % kHistoryLength;
    if (!count_ || observed + 1 < entries_[oldest].revision) {
        return {true, true, query};
    }
    Rect damage;
    for (std::size_t i = 0; i < count_; ++i) {
        const auto &entry = entries_[(oldest + i) % kHistoryLength];
        if (entry.revision <= observed) {
            continue;
        }
        if (entry.mapping_epoch != epoch) {
            return {true, true, query};
        }
        if (entry.full) {
            return {true, false, query};
        }
        for (std::size_t j = 0; j < entry.count; ++j) {
            damage = Union(damage, Intersection(entry.rectangles[j], query));
        }
    }
    return {!IsEmpty(damage), false, damage};
}

DependencyObservation Observe(const DamageHistory &history, DependencyStamp previous,
                              std::uint64_t identity, const Rect &query, std::uint64_t epoch)
{
    DependencyObservation result;
    result.stamp = {identity, history.Revision(), previous.sampled_revision, epoch};
    if (previous.identity != identity) {
        result.changed = true;
        result.stamp.sampled_revision = history.Revision();
        return result;
    }
    if (previous.mapping_epoch != epoch) {
        result.changed = true;
        result.fallback = true;
        result.stamp.sampled_revision = history.Revision();
        return result;
    }
    const auto damage = history.Since(previous.observed_revision, query, epoch);
    result.changed = damage.changed;
    result.fallback = damage.fallback;
    if (damage.changed) {
        result.stamp.sampled_revision = history.Revision();
    } else {
        result.advanced_without_damage = previous.observed_revision != history.Revision();
    }
    return result;
}
} // namespace prism::wm::effects
