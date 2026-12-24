#pragma once

#include "prism/contracts/theme.hpp"
#include "prism/core/types.hpp"
#include "prism/tree/tree_layout_config.hpp"
#include <algorithm>
#include <cmath>

namespace prism::wm {
// Resolved values only. Theme parsing and named token lookup belong to the
// launcher and SDK; bootstrap geometry has no reserved bands or decoration.
struct ThemeGeometry {
    double topbar_surface_height{};
    double dock_surface_height{};
    double topbar_shadow_bleed{};
    double dock_shadow_bleed{};
    double dock_max_width{1};
    double outer_gap{};
    double inner_gap{};

    static ThemeGeometry FromTheme(const contracts::ThemeSnapshot &theme) noexcept
    {
        ThemeGeometry out;
        out.topbar_surface_height = std::clamp(
            contracts::ThemeNumberValue(theme, "shell_top_height").value_or(0.0), 0.0, 4096.0);
        out.dock_surface_height = std::clamp(
            contracts::ThemeNumberValue(theme, "shell_bottom_height").value_or(0.0), 0.0, 4096.0);
        out.topbar_shadow_bleed = std::clamp(
            contracts::ThemeNumberValue(theme, "shell_top_shadow_bleed").value_or(0.0), 0.0, 256.0);
        out.dock_shadow_bleed = std::clamp(
            contracts::ThemeNumberValue(theme, "shell_bottom_shadow_bleed").value_or(0.0), 0.0,
            256.0);
        out.dock_max_width =
            std::clamp(contracts::ThemeNumberValue(theme, "dock_width").value_or(1.0), 1.0, 8192.0);
        out.outer_gap =
            std::clamp(contracts::ThemeNumberValue(theme, "outer_gap").value_or(0.0), 0.0, 256.0);
        out.inner_gap =
            std::clamp(contracts::ThemeNumberValue(theme, "inner_gap").value_or(0.0), 0.0, 256.0);
        return out;
    }

    core::Rect ShellRect(int role, int width, int height) const
    {
        if (role == 1) {
            return {0, 0, float(width), float(height)};
        }
        if (role == 2) {
            const int h =
                std::clamp(int(std::round(topbar_surface_height + topbar_shadow_bleed)), 1, height);
            return {0, 0, float(width), float(h)};
        }
        const int w = std::clamp(int(std::round(dock_max_width)), 1, width);
        const int h =
            std::clamp(int(std::round(dock_surface_height + dock_shadow_bleed)), 1, height);
        return {float((width - w) / 2), float(height - h), float(w), float(h)};
    }

    core::Rect WorkArea(int width, int height) const
    {
        const int top =
            std::clamp(int(std::round(topbar_surface_height)), 0, std::max(0, height - 1));
        const int bottom =
            std::clamp(int(std::round(dock_surface_height)), 0, std::max(0, height - top - 1));
        return {0, float(top), float(width), float(height - top - bottom)};
    }

    tree::TreeLayoutConfig TreeLayout() const
    {
        return {int(std::round(inner_gap)), int(std::round(outer_gap)), false, 0};
    }
};

struct DecorationState {
    std::uint64_t generation{};
    contracts::ThemeDecoration style{.enabled = false};
};

inline DecorationState ResolveDecoration(const contracts::ThemeSnapshot *theme, bool focused,
                                         bool fullscreen, bool shell)
{
    if (!theme) {
        return {};
    }
    if (shell) {
        return {theme->generation, {.enabled = false}};
    }
    return {theme->generation, fullscreen ? theme->fullscreen
                               : focused  ? theme->focused
                                          : theme->normal};
}
} // namespace prism::wm
