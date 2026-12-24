#pragma once

#include "prism/contracts/motion.hpp"
#include "prism/contracts/projective.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace prism::wm {

struct SurfaceProjectionPose {
    contracts::MotionPose2D plane;
    contracts::MotionProjection3D projection;
    bool operator==(const SurfaceProjectionPose &) const = default;
};

inline SurfaceProjectionPose
RestingSurfaceProjectionPose(const SurfaceProjectionPose &base) noexcept
{
    SurfaceProjectionPose pose = base;
    pose.plane.translate_x = 0.0;
    pose.plane.translate_y = 0.0;
    pose.plane.scale = 1.0;
    pose.plane.opacity = 1.0;
    pose.projection.rotate_x_degrees = 0.0;
    return pose;
}

inline SurfaceProjectionPose
RestingSurfaceProjectionPose(const contracts::MotionPose2D &base) noexcept
{
    return RestingSurfaceProjectionPose(SurfaceProjectionPose{base, {}});
}

inline bool ValidSurfaceProjectionPose(const SurfaceProjectionPose &pose) noexcept
{
    const auto &p = pose.plane;
    return std::isfinite(p.translate_x) && std::abs(p.translate_x) <= 16384 &&
           std::isfinite(p.translate_y) && std::abs(p.translate_y) <= 16384 &&
           std::isfinite(p.scale) && p.scale > 0 && p.scale <= 4 && std::isfinite(p.origin_x) &&
           p.origin_x >= 0 && p.origin_x <= 1 && std::isfinite(p.origin_y) && p.origin_y >= 0 &&
           p.origin_y <= 1 && std::isfinite(p.opacity) && p.opacity >= 0 && p.opacity <= 1 &&
           std::isfinite(pose.projection.rotate_x_degrees) &&
           std::abs(pose.projection.rotate_x_degrees) <= 45 &&
           std::isfinite(pose.projection.distance) && pose.projection.distance >= 256 &&
           pose.projection.distance <= 8192;
}

inline SurfaceProjectionPose MixSurfaceProjectionPose(const SurfaceProjectionPose &from,
                                                      const SurfaceProjectionPose &to,
                                                      double progress) noexcept
{
    const auto &a = from.plane;
    const auto &b = to.plane;
    const double unit = std::clamp(progress, 0.0, 1.0);
    return {{std::clamp(std::lerp(a.translate_x, b.translate_x, progress), -16384.0, 16384.0),
             std::clamp(std::lerp(a.translate_y, b.translate_y, progress), -16384.0, 16384.0),
             std::clamp(std::lerp(a.scale, b.scale, progress), 0.01, 4.0),
             std::clamp(std::lerp(a.origin_x, b.origin_x, unit), 0.0, 1.0),
             std::clamp(std::lerp(a.origin_y, b.origin_y, unit), 0.0, 1.0),
             std::clamp(std::lerp(a.opacity, b.opacity, unit), 0.0, 1.0)},
            {std::clamp(std::lerp(from.projection.rotate_x_degrees, to.projection.rotate_x_degrees,
                                  progress),
                        -45.0, 45.0),
             std::clamp(std::lerp(from.projection.distance, to.projection.distance, unit), 256.0,
                        8192.0)}};
}

// Uses the same pivot/front-plane convention as the client subtree projection.
// The window bounds determine the pivot; decoration padding shares the matrix.
inline std::optional<contracts::ProjectiveTransform>
SurfaceProjectionTransform(const SurfaceProjectionPose &pose,
                           contracts::LogicalRect window) noexcept
{
    if (!ValidSurfaceProjectionPose(pose) || !std::isfinite(window.x) || !std::isfinite(window.y) ||
        !std::isfinite(window.width) || !std::isfinite(window.height) || window.width <= 0 ||
        window.height <= 0) {
        return std::nullopt;
    }

    const auto &p = pose.plane;
    const double x = window.x + window.width * p.origin_x;
    const double y = window.y + window.height * p.origin_y;
    const double angle = pose.projection.rotate_x_degrees * std::numbers::pi / 180;
    const double q = -std::sin(angle) / pose.projection.distance;
    const double c = std::cos(angle);
    const double w = 1 - q * y;
    const double pivot_x = x + p.translate_x;
    const double pivot_y = y + p.translate_y;
    const contracts::ProjectiveTransform result{{p.scale, pivot_x * q, pivot_x * w - p.scale * x, 0,
                                                 p.scale * c + pivot_y * q,
                                                 pivot_y * w - p.scale * c * y, 0, q, w}};
    return contracts::MapProjectiveBounds(result, window) ? std::optional{result} : std::nullopt;
}

} // namespace prism::wm
