#include "prism/decoration/tiling_decoration_spec.hpp"
#include "prism/contracts/theme.hpp"
#include <algorithm>
#include <cmath>

namespace prism::decoration {
namespace {
core::Color ToCoreColor(contracts::Color c) noexcept
{
    return core::Color{c.r, c.g, c.b, c.a};
}
} // namespace

std::shared_ptr<TilingDecorationSpec> TilingDecorationSpec::CreateDefault()
{
    auto spec = std::make_shared<TilingDecorationSpec>();
    spec->theme_name = "DefaultTilingGlass";
    spec->gaps.inner = 10;
    spec->gaps.outer = 12;
    spec->gaps.smart_gaps = true;
    spec->border.width = 2.0f;
    spec->border.color_focused = core::Color{0, 122, 255, 230};
    spec->border.color_unfocused = core::Color{255, 255, 255, 30};
    spec->border.top_rim_specular = core::Color{255, 255, 255, 50};
    spec->border.corner_radius = 12.0f;

    spec->motion.fold.engine = MotionEngine::Spring;
    spec->motion.fold.damping = 0.82f;
    spec->motion.fold.stiffness = 240.0f;
    spec->motion.fold.duration_ms = 250.0f;
    spec->motion.fold.clip_content = true;
    spec->motion.fold.fade_content = true;

    spec->motion.fullscreen.engine = MotionEngine::CubicBezier;
    spec->motion.fullscreen.duration_ms = 280.0f;
    spec->motion.fullscreen.bezier_x1 = 0.16f;
    spec->motion.fullscreen.bezier_y1 = 1.00f;
    spec->motion.fullscreen.bezier_x2 = 0.30f;
    spec->motion.fullscreen.bezier_y2 = 1.00f;
    spec->motion.fullscreen.smart_gaps_collapse = true;

    spec->motion.split_move.engine = MotionEngine::Spring;
    spec->motion.split_move.damping = 0.76f;
    spec->motion.split_move.stiffness = 260.0f;
    spec->motion.split_move.duration_ms = 200.0f;

    spec->motion.focus.engine = MotionEngine::CubicBezier;
    spec->motion.focus.duration_ms = 150.0f;
    spec->motion.focus.bezier_x1 = 0.25f;
    spec->motion.focus.bezier_y1 = 0.10f;
    spec->motion.focus.bezier_x2 = 0.25f;
    spec->motion.focus.bezier_y2 = 1.00f;

    return spec;
}

std::shared_ptr<TilingDecorationSpec>
TilingDecorationSpec::FromTheme(const contracts::ThemeSnapshot &theme)
{
    auto spec = CreateDefault();
    spec->theme_name = theme.name.empty() ? theme.id : theme.name;

    spec->gaps.inner = static_cast<int>(std::round(
        std::clamp(contracts::ThemeNumberValue(theme, "inner_gap").value_or(10.0), 0.0, 256.0)));
    spec->gaps.outer = static_cast<int>(std::round(
        std::clamp(contracts::ThemeNumberValue(theme, "outer_gap").value_or(12.0), 0.0, 256.0)));

    spec->border.width = static_cast<float>(std::max(0.0, theme.focused.border_width));
    spec->border.color_focused = ToCoreColor(theme.focused.border);
    spec->border.color_unfocused = ToCoreColor(theme.normal.border);
    spec->border.corner_radius = static_cast<float>(std::max(0.0, theme.normal.radius));
    if (const auto sheen = contracts::ThemeColorValue(theme, "auroraSheen")) {
        spec->border.top_rim_specular = ToCoreColor(*sheen);
    }

    if (const auto window_tint = contracts::ThemeColorValue(theme, "windowTint")) {
        spec->backdrop.bg_focused = ToCoreColor(*window_tint);
        spec->backdrop.bg_unfocused = ToCoreColor(*window_tint);
    }
    if (const auto blur = contracts::ThemeNumberValue(theme, "blur_radius")) {
        spec->backdrop.blur_radius = static_cast<float>(std::clamp(*blur, 0.0, 64.0));
    }
    if (const auto panel_tint = contracts::ThemeColorValue(theme, "panelTint")) {
        spec->header.bg_focused = ToCoreColor(*panel_tint);
        spec->header.bg_unfocused = ToCoreColor(*panel_tint);
    }
    if (const auto text = contracts::ThemeColorValue(theme, "text")) {
        spec->header.title_focused = ToCoreColor(*text);
    }
    if (const auto muted = contracts::ThemeColorValue(theme, "mutedText")) {
        spec->header.title_unfocused = ToCoreColor(*muted);
    }
    if (const auto accent = contracts::ThemeColorValue(theme, "accent")) {
        spec->drop_zone.border_color = ToCoreColor(*accent);
        spec->drop_zone.fill_color =
            core::Color{accent->r, accent->g, accent->b, static_cast<uint8_t>(64)};
    }
    if (const auto accent_soft = contracts::ThemeColorValue(theme, "accentSoft")) {
        spec->drop_zone.fill_color = ToCoreColor(*accent_soft);
    }
    return spec;
}

} // namespace prism::decoration
