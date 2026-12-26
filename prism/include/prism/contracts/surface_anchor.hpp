#pragma once

#include "prism/contracts/types.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace prism::contracts {

inline constexpr std::size_t kMaxSurfaceAnchors = 64U;

enum class SurfaceAnchorTargetKind : std::uint32_t {
    WindowMinimize = 1U,
    WindowOverview = 2U,
};

constexpr bool ValidSurfaceAnchorTargetKind(SurfaceAnchorTargetKind kind) noexcept
{
    return kind == SurfaceAnchorTargetKind::WindowMinimize ||
           kind == SurfaceAnchorTargetKind::WindowOverview;
}

// Pure UI/Scene surface-local geometry export (domain-neutral, zero WM types).
struct SurfaceAnchorExport {
    std::string key;
    LogicalRect bounds{};
    double corner_radius{};

    bool operator==(const SurfaceAnchorExport &other) const noexcept
    {
        return key == other.key && bounds.x == other.bounds.x && bounds.y == other.bounds.y &&
               bounds.width == other.bounds.width && bounds.height == other.bounds.height &&
               corner_radius == other.corner_radius;
    }
};

// Host-side declarative binding connecting a UI surfaceAnchor key to a typed
// compositor target without exposing coordinates to business modules.
struct SurfaceAnchorBinding {
    std::string key;
    SurfaceAnchorTargetKind target_kind{SurfaceAnchorTargetKind::WindowMinimize};
    std::uint64_t target_id{};

    bool operator==(const SurfaceAnchorBinding &other) const noexcept
    {
        return key == other.key && target_kind == other.target_kind && target_id == other.target_id;
    }
};

// Typed transport payload committed atomically with the owning surface.
struct ResolvedSurfaceAnchor {
    SurfaceAnchorTargetKind target_kind{SurfaceAnchorTargetKind::WindowMinimize};
    std::uint64_t target_id{};
    LogicalRect bounds{};
    double corner_radius{};

    bool operator==(const ResolvedSurfaceAnchor &other) const noexcept
    {
        return target_kind == other.target_kind && target_id == other.target_id &&
               bounds.x == other.bounds.x && bounds.y == other.bounds.y &&
               bounds.width == other.bounds.width && bounds.height == other.bounds.height &&
               corner_radius == other.corner_radius;
    }
};

inline bool IsValidResolvedSurfaceAnchor(const ResolvedSurfaceAnchor &anchor) noexcept
{
    if (!ValidSurfaceAnchorTargetKind(anchor.target_kind) || anchor.target_id == 0U) {
        return false;
    }
    if (!std::isfinite(anchor.bounds.x) || !std::isfinite(anchor.bounds.y) ||
        !std::isfinite(anchor.bounds.width) || !std::isfinite(anchor.bounds.height) ||
        !std::isfinite(anchor.corner_radius)) {
        return false;
    }
    if (anchor.bounds.x < -8192.0 || anchor.bounds.x > 8192.0 || anchor.bounds.y < -8192.0 ||
        anchor.bounds.y > 8192.0) {
        return false;
    }
    if (anchor.bounds.width <= 0.0 || anchor.bounds.width > 8192.0 || anchor.bounds.height <= 0.0 ||
        anchor.bounds.height > 8192.0) {
        return false;
    }
    return anchor.corner_radius >= 0.0 && anchor.corner_radius <= 256.0;
}

inline void ValidateResolvedSurfaceAnchor(const ResolvedSurfaceAnchor &anchor)
{
    if (!IsValidResolvedSurfaceAnchor(anchor)) {
        throw std::invalid_argument("Invalid surface anchor bounds or target");
    }
}

} // namespace prism::contracts
