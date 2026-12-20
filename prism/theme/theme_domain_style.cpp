#include "theme_domain_p.hpp"
#include <array>
#include <set>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;

contracts::ThemeMaterial Material(const BoundDomain &node, ThemeTokenResolver &tokens)
{
    contracts::ThemeMaterial out;
    out.name = ThemeText(node, Role::Name);
    out.tint = tokens.Color(node, Role::Tint);
    out.radius = tokens.Number(node, Role::Radius);
    out.backdrop_blur = tokens.Number(node, Role::Blur);
    out.border_width = tokens.Number(node, Role::BorderWidth);
    out.border = tokens.Color(node, Role::Border);
    out.shadow_blur = tokens.Number(node, Role::ShadowBlur);
    out.shadow_y = tokens.Number(node, Role::ShadowY);
    out.shadow = tokens.Color(node, Role::Shadow);
    out.shadow_spread = tokens.OptionalNumber(node, Role::ShadowSpread, 0.0);
    out.shadow_style =
        static_cast<contracts::ShadowStyle>(OptionalThemeCode(node, Role::ShadowStyle).value_or(0));
    out.ambient_shadow_blur = tokens.OptionalNumber(node, Role::AmbientShadowBlur, 0.0);
    out.ambient_shadow_y = tokens.OptionalNumber(node, Role::AmbientShadowY, 0.0);
    out.ambient_shadow_spread = tokens.OptionalNumber(node, Role::AmbientShadowSpread, 0.0);
    out.ambient_shadow = tokens.OptionalColor(node, Role::AmbientShadow, contracts::Color{});
    out.inner_shadow_blur = tokens.Number(node, Role::InnerShadowBlur);
    out.inner_shadow_y = tokens.Number(node, Role::InnerShadowY);
    out.inner_shadow = tokens.Color(node, Role::InnerShadow);
    out.input_shape = static_cast<contracts::ThemeInputShape>(ThemeCode(node, Role::InputShape));
    return out;
}

contracts::ThemeLayout Layout(const BoundDomain &node, ThemeTokenResolver &tokens)
{
    return {tokens.Number(node, Role::TopbarSurfaceHeight),
            tokens.Number(node, Role::DockSurfaceHeight), tokens.Number(node, Role::DockMaxWidth),
            tokens.Number(node, Role::OuterGap), tokens.Number(node, Role::InnerGap)};
}

contracts::ThemeControls Controls(const BoundDomain &node, ThemeTokenResolver &tokens)
{
    return {tokens.Color(node, Role::Hover),
            tokens.Color(node, Role::Focus),
            tokens.Color(node, Role::ToggleKnob),
            tokens.Number(node, Role::FocusWidth),
            tokens.Number(node, Role::ToggleInset),
            tokens.Number(node, Role::ToggleKnobRadius),
            tokens.Number(node, Role::ToggleTrackRadius),
            tokens.Number(node, Role::InnerShadowY)};
}

contracts::ThemeDecoration Decoration(const BoundDomain &node, ThemeTokenResolver &tokens,
                                      const contracts::ThemeMaterial &window)
{
    return {std::get<bool>(std::get<PropertyValue>(ThemeField(node, Role::Enabled).value)),
            window.radius,
            tokens.Number(node, Role::BorderWidth),
            tokens.Color(node, Role::Border),
            tokens.Number(node, Role::ShadowBlur),
            tokens.Number(node, Role::ShadowY),
            tokens.Color(node, Role::Shadow)};
}
} // namespace

contracts::ThemeSnapshot ThemeAppearance(const BoundDomain &root, CatalogLease catalog,
                                         SourceOrigin origin, ThemeTokens declarations,
                                         unsigned scheme)
{
    ThemeTokenResolver tokens(std::move(catalog), origin, std::move(declarations));
    contracts::ThemeSnapshot out;
    out.schema_version = 5;
    out.id = ThemeText(root, Role::Id);
    out.name = ThemeText(root, Role::Name);
    out.color_scheme = scheme == 0 ? "dark" : "light";
    out.icon_theme = OptionalThemeText(root, Role::IconTheme).value_or("prism-default");
    if (!ThemeIdentifier(out.icon_theme)) {
        ThemeError(origin, root.span, "Invalid icon theme ID: " + out.icon_theme);
    }
    tokens.Append(out);

    std::set<std::string> materials;
    bool layout = false, controls = false;
    for (const auto &node : root.children) {
        switch (node.strategy) {
        case Strategy::ThemeMaterial: {
            const auto name = ThemeText(node, Role::Name);
            if (!ThemeIdentifier(name) || !materials.insert(name).second) {
                ThemeError(origin, node.span, "Invalid or duplicate theme material: " + name);
            }
            out.materials.push_back(Material(node, tokens));
            break;
        }
        case Strategy::ThemeLayout:
            if (layout) {
                ThemeError(origin, node.span, "Duplicate theme layout");
            }
            layout = true;
            out.layout = Layout(node, tokens);
            break;
        case Strategy::ThemeControls:
            if (controls) {
                ThemeError(origin, node.span, "Duplicate theme controls");
            }
            controls = true;
            out.controls = Controls(node, tokens);
            break;
        default:
            break;
        }
    }
    for (const auto *name : {"window", "panel", "card", "control"}) {
        if (!materials.contains(name)) {
            ThemeError(origin, root.span, "Missing semantic material: " + std::string(name));
        }
    }

    const auto *window = contracts::FindThemeMaterial(out, "window");
    std::set<unsigned> states;
    const std::array targets{&out.normal, &out.focused, &out.fullscreen};
    for (const auto &node : root.children) {
        if (node.strategy != Strategy::ThemeDecoration) {
            continue;
        }
        const auto state = ThemeCode(node, Role::State);
        if (state >= targets.size() || !states.insert(state).second ||
            ThemeCode(node, Role::Shape) != 0) {
            ThemeError(origin, node.span, "Invalid or duplicate theme decoration");
        }
        *targets[state] = Decoration(node, tokens, *window);
    }
    if (!layout || !controls || states.size() != targets.size()) {
        ThemeError(origin, root.span, "Theme needs layout, controls and all decoration states");
    }

    try {
        contracts::ValidateThemeAppearance(out);
    } catch (const std::invalid_argument &error) {
        ThemeError(origin, root.span, error.what());
    }
    return out;
}
} // namespace prism::runtime
