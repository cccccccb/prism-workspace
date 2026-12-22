#include "prism/runtime/theme_tokens.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include <algorithm>

namespace prism::runtime {
std::optional<PropertyValue> ResolveThemeToken(const contracts::ThemeSnapshot &theme,
                                               std::string_view name)
{
    if (const auto number = contracts::ThemeNumberValue(theme, name)) {
        return *number;
    }
    if (const auto color = contracts::ThemeColorValue(theme, name)) {
        return *color;
    }
    if (const auto text = contracts::ThemeStringValue(theme, name)) {
        return std::string(*text);
    }
    return std::nullopt;
}

ControlStyle ResolveControlStyle(const contracts::ThemeSnapshot &theme) noexcept
{
    ControlStyle out;
    out.hover = contracts::ThemeColorValue(theme, "hover").value_or(contracts::Color{});
    out.focus = contracts::ThemeColorValue(theme, "focus").value_or(contracts::Color{});
    out.toggle_knob = contracts::ThemeColorValue(theme, "toggleKnob").value_or(contracts::Color{});
    out.focus_width = std::clamp(
        contracts::ThemeNumberValue(theme, "control_focus_width").value_or(2.0), 0.0, 32.0);
    out.toggle_inset =
        std::clamp(contracts::ThemeNumberValue(theme, "toggle_inset").value_or(2.0), 0.0, 64.0);
    out.toggle_knob_radius = std::clamp(
        contracts::ThemeNumberValue(theme, "toggle_knob_radius").value_or(9.0), 0.0, 256.0);
    out.toggle_track_radius = std::clamp(
        contracts::ThemeNumberValue(theme, "toggle_track_radius").value_or(11.0), 0.0, 256.0);
    out.inner_shadow_y = std::clamp(
        contracts::ThemeNumberValue(theme, "inner_shadow_y").value_or(1.0), -128.0, 128.0);
    return out;
}
} // namespace prism::runtime
