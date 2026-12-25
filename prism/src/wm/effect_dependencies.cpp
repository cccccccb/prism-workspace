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

KawaseParams ComputeKawaseParams(double blur_radius, int base_width, int base_height) noexcept
{
    if (!std::isfinite(blur_radius) || blur_radius <= 0.0 || base_width <= 0 || base_height <= 0) {
        return {0, 0.0f};
    }

    int levels = 1;
    double offset = 1.0;
    if (blur_radius <= 6.0) {
        levels = 1;
        offset = 0.5 + 0.75 * (blur_radius / 6.0);
    } else if (blur_radius <= 16.0) {
        levels = 2;
        offset = 0.65 + 0.75 * ((blur_radius - 6.0) / 10.0);
    } else if (blur_radius <= 32.0) {
        levels = 3;
        offset = 0.75 + 0.75 * ((blur_radius - 16.0) / 16.0);
    } else {
        levels = 4;
        offset = 0.85 + 0.75 * std::min(1.0, (blur_radius - 32.0) / 32.0);
    }

    int max_levels = 1;
    int mw = base_width;
    int mh = base_height;
    while (max_levels < static_cast<int>(kMaxKawaseLevels) && mw > 4 && mh > 4) {
        mw = std::max(2, (mw + 1) / 2);
        mh = std::max(2, (mh + 1) / 2);
        ++max_levels;
    }
    if (levels > max_levels) {
        offset = std::min(1.8, offset * (1.0 + 0.25 * (levels - max_levels)));
        levels = max_levels;
    }
    return {levels, static_cast<float>(std::clamp(offset, 0.5, 1.8))};
}

std::pair<int, int> KawaseMipSize(int base_width, int base_height, int level) noexcept
{
    int w = std::max(1, base_width);
    int h = std::max(1, base_height);
    for (int i = 0; i < level; ++i) {
        w = std::max(2, (w + 1) / 2);
        h = std::max(2, (h + 1) / 2);
    }
    return {w, h};
}

Rect MaterialDamage(const Rect &input, const Rect &output, double radius)
{
    if (!IsFinite(input) || !IsFinite(output) || !std::isfinite(radius) || radius < 0) {
        return output;
    }
    if (IsEmpty(input)) {
        return {};
    }
    const int half_w = std::max(1, (int(std::ceil(output.width)) + 1) / 2);
    const int half_h = std::max(1, (int(std::ceil(output.height)) + 1) / 2);
    const KawaseParams params = ComputeKawaseParams(radius, half_w, half_h);
    const double kawase_reach =
        params.levels > 0 ? 3.0 * double(params.offset) * double((1 << params.levels) - 1) : 0.0;
    const double halo = std::ceil(std::max(radius, kawase_reach)) + 16.0;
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
} // namespace

std::optional<RepaintPlan> PlanRepaint(const Rect &damage, const Rect &output, double radius)
{
    if (!IsFinite(damage) || !IsFinite(output) || IsEmpty(damage) || IsEmpty(output) ||
        !std::isfinite(radius) || radius <= 0 || radius > 8192 || output.width > 8192 ||
        output.height > 8192 || output.width != std::floor(output.width) ||
        output.height != std::floor(output.height)) {
        return std::nullopt;
    }

    const int width = int(output.width);
    const int height = int(output.height);
    const int half_width = (width + 1) / 2;
    const int half_height = (height + 1) / 2;
    const KawaseParams params = ComputeKawaseParams(radius, half_width, half_height);
    if (params.levels <= 0) {
        return std::nullopt;
    }

    RepaintPlan plan;
    plan.levels = params.levels;
    plan.material =
        PixelBounds(damage.x - output.x, damage.y - output.y, damage.x + damage.width - output.x,
                    damage.y + damage.height - output.y, width, height);
    const auto &m = plan.material;
    const auto full_material = std::uint64_t(width) * height;
    if (!m.Area() || m.Area() * 4 > full_material) {
        return std::nullopt;
    }

    std::array<std::pair<int, int>, kMaxKawaseLevels + 1> dims{};
    for (int lvl = 0; lvl <= params.levels; ++lvl) {
        dims[static_cast<std::size_t>(lvl)] = KawaseMipSize(half_width, half_height, lvl);
    }

    const int guard = int(std::ceil(params.offset)) + 3;

    // Reverse pass 1: material -> up[0] -> up[1] -> ... -> up[levels - 1].
    plan.up[0] = PixelBounds(m.x / 2.0 - 2.0, m.y / 2.0 - 2.0, (m.x + m.width) / 2.0 + 2.0,
                             (m.y + m.height) / 2.0 + 2.0, half_width, half_height);
    PixelRegion need = plan.up[0];
    for (int lvl = 0; lvl < params.levels; ++lvl) {
        const auto [src_w, src_h] = dims[static_cast<std::size_t>(lvl + 1)];
        const auto [dst_w, dst_h] = dims[static_cast<std::size_t>(lvl)];
        const double sx = double(src_w) / double(dst_w);
        const double sy = double(src_h) / double(dst_h);
        need = PixelBounds(need.x * sx - guard, need.y * sy - guard,
                           (need.x + need.width) * sx + guard, (need.y + need.height) * sy + guard,
                           src_w, src_h);
        if (lvl + 1 < params.levels) {
            plan.up[static_cast<std::size_t>(lvl + 1)] = need;
        }
    }

    // Reverse pass 2: down[levels - 1] -> ... -> down[0] -> capture.
    plan.down[static_cast<std::size_t>(params.levels - 1)] = need;
    for (int lvl = params.levels - 1; lvl >= 0; --lvl) {
        const auto [src_w, src_h] = dims[static_cast<std::size_t>(lvl)];
        const auto [dst_w, dst_h] = dims[static_cast<std::size_t>(lvl + 1)];
        const double sx = double(src_w) / double(dst_w);
        const double sy = double(src_h) / double(dst_h);
        const auto &cur = plan.down[static_cast<std::size_t>(lvl)];
        need = PixelBounds(cur.x * sx - guard, cur.y * sy - guard, (cur.x + cur.width) * sx + guard,
                           (cur.y + cur.height) * sy + guard, src_w, src_h);
        if (lvl > 0) {
            plan.down[static_cast<std::size_t>(lvl - 1)] = need;
        }
    }
    plan.capture = need;

    std::uint64_t work = m.Area() + plan.capture.Area();
    std::uint64_t full_work = full_material + std::uint64_t(half_width) * half_height;
    for (int lvl = 0; lvl < params.levels; ++lvl) {
        work += plan.down[static_cast<std::size_t>(lvl)].Area();
        work += plan.up[static_cast<std::size_t>(lvl)].Area();
        const auto [dw, dh] = dims[static_cast<std::size_t>(lvl + 1)];
        const auto [uw, uh] = dims[static_cast<std::size_t>(lvl)];
        full_work += std::uint64_t(dw) * dh + std::uint64_t(uw) * uh;
    }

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
