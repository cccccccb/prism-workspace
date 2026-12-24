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

struct DecorationState {
    std::uint64_t generation{};
    contracts::ThemeDecoration style{.enabled = false};
};

inline DecorationState ResolveDecoration(const contracts::ThemeSnapshot *theme, bool focused,
                                         bool fullscreen, bool undecorated)
{
    if (!theme) {
        return {};
    }
    if (undecorated) {
        return {theme->generation, {.enabled = false}};
    }
    return {theme->generation, fullscreen ? theme->fullscreen
                               : focused  ? theme->focused
                                          : theme->normal};
}
} // namespace prism::wm
