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
    return {ThemeText(node, Role::Name),
            tokens.Color(node, Role::Tint),
            tokens.Number(node, Role::Radius),
            tokens.Number(node, Role::Blur),
            tokens.Number(node, Role::BorderWidth),
            tokens.Color(node, Role::Border),
            tokens.Number(node, Role::ShadowBlur),
            tokens.Number(node, Role::ShadowY),
            tokens.Color(node, Role::Shadow),
            tokens.Number(node, Role::InnerShadowBlur),
            tokens.Number(node, Role::InnerShadowY),
            tokens.Color(node, Role::InnerShadow),
            static_cast<contracts::ThemeInputShape>(ThemeCode(node, Role::InputShape))};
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
