#pragma once

#include "prism/runtime/popup_surface.hpp"

namespace prism::sdk {
inline bool SameChildSurfaceIntent(const runtime::PopupSurfaceRequest &a,
                                   const runtime::PopupSurfaceRequest &b) noexcept
{
    if (a.kind != b.kind || a.scene != b.scene || a.popup_token != b.popup_token ||
        a.active_node != b.active_node || a.trigger != b.trigger ||
        a.parent_window_geometry != b.parent_window_geometry ||
        a.desired_geometry != b.desired_geometry) {
        return false;
    }
    if (a.kind == runtime::ChildSurfaceKind::Dialog) {
        // Parent activation configures and resolved owner-space movement do
        // not replace the independent child toplevel or its committed pixels.
        return true;
    }
    return a.parent_configure_generation == b.parent_configure_generation && a.anchor == b.anchor &&
           a.gap == b.gap && a.horizontal_alignment == b.horizontal_alignment &&
           a.vertical_preference == b.vertical_preference;
}

inline bool ChildParentConfigureMatches(const runtime::PopupSurfaceRequest &request,
                                        std::uint64_t configure_generation,
                                        contracts::LogicalSize parent_size) noexcept
{
    if (!request.parent_configure_generation || !configure_generation ||
        request.parent_configure_generation > configure_generation) {
        return false;
    }
    if (request.kind == runtime::ChildSurfaceKind::Dialog) {
        return request.parent_window_geometry.width == parent_size.width &&
               request.parent_window_geometry.height == parent_size.height;
    }
    return request.parent_configure_generation == configure_generation;
}
} // namespace prism::sdk
