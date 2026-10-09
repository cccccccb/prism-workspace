#pragma once

#include "prism/contracts/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace prism::contracts {

// Row-major homogeneous 2D matrix. Positive w is the visible front plane.
struct ProjectiveTransform {
    std::array<double, 9> values{1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool operator==(const ProjectiveTransform &) const noexcept = default;
};

inline std::optional<ProjectiveTransform>
InvertProjectiveTransform(const ProjectiveTransform &transform) noexcept
{
    const auto &m = transform.values;
    for (const auto value : m) {
        if (!std::isfinite(value) || std::abs(value) > 1e6) {
            return std::nullopt;
        }
    }

    ProjectiveTransform inverse{
        {m[4] * m[8] - m[5] * m[7], m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4],
         m[5] * m[6] - m[3] * m[8], m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5],
         m[3] * m[7] - m[4] * m[6], m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3]}};
    const auto determinant =
        m[0] * inverse.values[0] + m[1] * inverse.values[3] + m[2] * inverse.values[6];
    if (!std::isfinite(determinant) || std::abs(determinant) <= 1e-12) {
        return std::nullopt;
    }
    for (auto &value : inverse.values) {
        value /= determinant;
        if (!std::isfinite(value) || std::abs(value) > 1e6) {
            return std::nullopt;
        }
    }
    return inverse;
}

inline std::optional<LogicalPoint> MapProjectivePoint(const ProjectiveTransform &transform,
                                                      LogicalPoint point) noexcept
{
    const auto &m = transform.values;
    const auto w = m[6] * point.x + m[7] * point.y + m[8];
    if (!std::isfinite(w) || w <= 1e-5) {
        return std::nullopt;
    }
    const LogicalPoint result{(m[0] * point.x + m[1] * point.y + m[2]) / w,
                              (m[3] * point.x + m[4] * point.y + m[5]) / w};
    if (!std::isfinite(result.x) || !std::isfinite(result.y)) {
        return std::nullopt;
    }
    return result;
}

inline std::optional<LogicalRect> MapProjectiveBounds(const ProjectiveTransform &transform,
                                                      LogicalRect bounds) noexcept
{
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) || !std::isfinite(bounds.width) ||
        !std::isfinite(bounds.height) || bounds.width < 0 || bounds.height < 0) {
        return std::nullopt;
    }

    const std::array<LogicalPoint, 4> corners{
        {{bounds.x, bounds.y},
         {bounds.x + bounds.width, bounds.y},
         {bounds.x, bounds.y + bounds.height},
         {bounds.x + bounds.width, bounds.y + bounds.height}}};
    const auto first = MapProjectivePoint(transform, corners[0]);
    if (!first) {
        return std::nullopt;
    }
    double left = first->x;
    double top = first->y;
    double right = first->x;
    double bottom = first->y;
    for (std::size_t i = 1; i < corners.size(); ++i) {
        const auto mapped = MapProjectivePoint(transform, corners[i]);
        if (!mapped) {
            return std::nullopt;
        }
        left = std::min(left, mapped->x);
        top = std::min(top, mapped->y);
        right = std::max(right, mapped->x);
        bottom = std::max(bottom, mapped->y);
    }
    const LogicalRect result{left, top, right - left, bottom - top};
    if (!std::isfinite(result.width) || !std::isfinite(result.height)) {
        return std::nullopt;
    }
    return result;
}

// Mathematical inverse mapping only; the caller still owns snapshot/clip/input policy.
inline std::optional<LogicalPoint> UnmapProjectivePoint(const ProjectiveTransform &transform,
                                                        LogicalPoint point) noexcept
{
    const auto inverse = InvertProjectiveTransform(transform);
    if (!inverse) {
        return std::nullopt;
    }
    const auto local = MapProjectivePoint(*inverse, point);
    if (!local) {
        return std::nullopt;
    }
    const auto roundtrip = MapProjectivePoint(transform, *local);
    if (!roundtrip || std::abs(roundtrip->x - point.x) > 1e-6 * (1 + std::abs(point.x)) ||
        std::abs(roundtrip->y - point.y) > 1e-6 * (1 + std::abs(point.y))) {
        return std::nullopt;
    }
    return local;
}

} // namespace prism::contracts
