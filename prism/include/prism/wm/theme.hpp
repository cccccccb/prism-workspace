#pragma once

#include "prism/contracts/shell_surface.hpp"
#include "prism/contracts/theme.hpp"
#include "prism/core/types.hpp"
#include "prism/tree/tree_layout_config.hpp"
#include <algorithm>
#include <cmath>

namespace prism::wm {
// Resolved values only. Theme parsing and named token lookup belong to the
// launcher and SDK; bootstrap geometry has no reserved bands or decoration.
struct ThemeGeometry {
    double outer_gap{};
    double inner_gap{};

    static ThemeGeometry FromTheme(const contracts::ThemeSnapshot &theme) noexcept
    {
        ThemeGeometry out;
        out.outer_gap =
            std::clamp(contracts::ThemeNumberValue(theme, "outer_gap").value_or(0.0), 0.0, 256.0);
        out.inner_gap =
            std::clamp(contracts::ThemeNumberValue(theme, "inner_gap").value_or(0.0), 0.0, 256.0);
        return out;
    }

    tree::TreeLayoutConfig TreeLayout() const
    {
        return {int(std::round(inner_gap)), int(std::round(outer_gap)), false, 0};
    }
};

inline core::Rect ComputeShellSurfaceRect(const contracts::ShellSurfaceSpec &spec, int width,
                                          int height) noexcept
{
    using contracts::ShellAnchor;
    const int safe_w = std::max(1, width);
    const int safe_h = std::max(1, height);

    const bool left = spec.HasAnchor(ShellAnchor::Left);
    const bool right = spec.HasAnchor(ShellAnchor::Right);
    const bool top = spec.HasAnchor(ShellAnchor::Top);
    const bool bottom = spec.HasAnchor(ShellAnchor::Bottom);

    int w = (left && right) ? safe_w
                            : (spec.width > 0U ? std::clamp<int>(spec.width, 1, safe_w) : safe_w);
    int h = (top && bottom) ? safe_h
                            : (spec.height > 0U ? std::clamp<int>(spec.height, 1, safe_h) : safe_h);

    int x = 0;
    if (left && right) {
        x = 0;
    } else if (left) {
        x = 0;
    } else if (right) {
        x = safe_w - w;
    } else {
        x = (safe_w - w) / 2;
    }

    int y = 0;
    if (top && bottom) {
        y = 0;
    } else if (top) {
        y = 0;
    } else if (bottom) {
        y = safe_h - h;
    } else {
        y = (safe_h - h) / 2;
    }

    return {float(x), float(y), float(w), float(h)};
}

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
