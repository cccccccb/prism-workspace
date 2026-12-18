#pragma once

#include "prism/runtime/popup_surface.hpp"

namespace prism::sdk {
inline bool SameChildSurfaceIntent(const runtime::PopupSurfaceRequest &a,
                                   const runtime::PopupSurfaceRequest &b) noexcept
{
    return runtime::SameChildSurfaceIntent(a, b);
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
