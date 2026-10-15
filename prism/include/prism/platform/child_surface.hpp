#pragma once

#include "prism/contracts/events.hpp"
#include "prism/platform/presentation.hpp"

#include <cstdint>
#include <variant>

namespace prism::platform {
struct WaylandSurfaceTarget {
    std::uint64_t surface_lifetime_id{};
    std::uint64_t configure_generation{};

    explicit operator bool() const noexcept
    {
        return surface_lifetime_id && configure_generation;
    }

    bool operator==(const WaylandSurfaceTarget &) const = default;
};

struct WaylandSurfaceInput {
    WaylandSurfaceTarget target;
    PixelSubmissionId submission;
    contracts::WindowEvent event;
};

struct WaylandSurfacePresentation {
    WaylandSurfaceTarget target;
    PixelPresentation presentation;
};

struct WaylandSurfaceFrameReady {
    WaylandSurfaceTarget target;
    PixelSubmissionId submission;
};

enum class WaylandSurfaceCloseReason {
    Requested,
    ParentClosed,
    CompositorDismissed,
    ProtocolFailure
};

struct WaylandSurfaceConfigure {
    // Functional geometry excludes shadows. Popup positions are relative to
    // the parent; toplevel dialog bounds use origin (0, 0).
    contracts::LogicalRect bounds;
    std::uint32_t serial{};
    std::uint64_t generation{};
};

struct WaylandSurfaceBufferLayout {
    // Buffer pixels and surface logical coordinates coincide at scale 1.
    contracts::BufferSize buffer_size;
    contracts::LogicalRect window_geometry;
    std::uint64_t configure_generation{};

    bool operator==(const WaylandSurfaceBufferLayout &other) const noexcept
    {
        return buffer_size.width == other.buffer_size.width &&
               buffer_size.height == other.buffer_size.height &&
               window_geometry == other.window_geometry &&
               configure_generation == other.configure_generation;
    }
};

struct WaylandSurfaceClosed {
    WaylandSurfaceCloseReason reason{WaylandSurfaceCloseReason::Requested};
    WaylandSurfaceTarget target;
};

using WaylandSurfaceEvent =
    std::variant<WaylandSurfaceConfigure, WaylandSurfaceClosed, WaylandSurfaceFrameReady>;

} // namespace prism::platform
