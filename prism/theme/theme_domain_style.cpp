#include "theme_domain_p.hpp"
#include <array>
#include <set>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;

struct FieldBinding {
    const BoundDomainField *field{};
    SourceOrigin origin;
};

struct ShadowNodeBinding {
    const BoundDomain *node{};
    SourceOrigin origin;
};

struct MaterialAccumulator {
    std::string name;
    std::optional<std::string> extends_name;
    std::map<Role, FieldBinding> fields;
    bool has_shadow_override{false};
    std::vector<ShadowNodeBinding> shadows;
    SourceSpan span{};
    SourceOrigin origin;
};

struct ResolvedMaterialData {
    std::map<Role, FieldBinding> fields;
    std::vector<ShadowNodeBinding> shadows;
};

struct DecorationAccumulator {
    bool present{false};
    std::map<Role, FieldBinding> fields;
    SourceSpan span{};
    SourceOrigin origin;
};

void MergeMaterialFields(MaterialAccumulator &target, const BoundDomain &node,
                         const SourceOrigin &origin, bool allow_extends)
{
    if (const auto parent = OptionalThemeText(node, Role::Extends)) {
        if (!allow_extends) {
            ThemeError(origin, node.span,
                       "Palette material override cannot declare extends: " + target.name);
        }
        if (!ThemeIdentifier(*parent) || *parent == target.name) {
            ThemeError(origin, node.span, "Invalid material extends target: " + *parent);
        }
        target.extends_name = *parent;
    }

    for (const auto &[role, field] : node.fields) {
        if (role == Role::Name || role == Role::Extends) {
            continue;
        }
        if (role == Role::ClearShadows) {
            if (const auto *val = std::get_if<PropertyValue>(&field.value)) {
                if (const auto *flag = std::get_if<bool>(val); flag && *flag) {
                    target.has_shadow_override = true;
                    target.shadows.clear();
                }
            }
            continue;
        }
        target.fields.insert_or_assign(role, FieldBinding{&field, origin});
    }

    if (!node.children.empty()) {
        target.has_shadow_override = true;
        target.shadows.clear();
        for (const auto &child : node.children) {
            if (child.strategy != Strategy::ThemeShadow) {
                ThemeError(origin, child.span,
                           "Unsupported child inside material '" + target.name + "'");
            }
            target.shadows.push_back({&child, origin});
        }
    }

    target.span = node.span;
    target.origin = origin;
}

ResolvedMaterialData
ResolveMaterialFields(const std::string &name,
                      const std::map<std::string, MaterialAccumulator, std::less<>> &materials,
                      std::set<std::string> &visiting, std::size_t depth)
{
    const auto &acc = materials.at(name);
    if (depth > 8) {
        ThemeError(acc.origin, acc.span, "Material inheritance depth exceeded: " + name);
    }
    if (!visiting.insert(name).second) {
        ThemeError(acc.origin, acc.span, "Material inheritance cycle: " + name);
    }

    ResolvedMaterialData resolved;
    if (acc.extends_name) {
        const auto parent_it = materials.find(*acc.extends_name);
        if (parent_it == materials.end()) {
            ThemeError(acc.origin, acc.span,
                       "Unknown base material '" + *acc.extends_name + "' extended by '" + name +
                           "'");
        }
        resolved = ResolveMaterialFields(*acc.extends_name, materials, visiting, depth + 1);
    }
    for (const auto &[role, binding] : acc.fields) {
        resolved.fields.insert_or_assign(role, binding);
    }
    if (acc.has_shadow_override) {
        resolved.shadows = acc.shadows;
    }
    visiting.erase(name);
    return resolved;
}

const FieldBinding &RequireField(const std::map<Role, FieldBinding> &fields, Role role,
                                 const SourceOrigin &origin, SourceSpan span,
                                 const char *field_name, const std::string &owner)
{
    const auto it = fields.find(role);
    if (it == fields.end() || !it->second.field) {
        ThemeError(origin, span,
                   "Missing required field '" + std::string(field_name) + "' in " + owner);
    }
    return it->second;
}

double OptionalNum(const std::map<Role, FieldBinding> &fields, Role role,
                   ThemeTokenResolver &tokens, double fallback)
{
    const auto it = fields.find(role);
    if (it == fields.end() || !it->second.field) {
        return fallback;
    }
    return tokens.NumberField(*it->second.field, it->second.origin);
}

unsigned OptionalCode(const std::map<Role, FieldBinding> &fields, Role role, unsigned fallback)
{
    const auto it = fields.find(role);
    if (it == fields.end() || !it->second.field || !it->second.field->code) {
        return fallback;
    }
    return *it->second.field->code;
}

bool OptionalBool(const std::map<Role, FieldBinding> &fields, Role role, bool fallback)
{
    const auto it = fields.find(role);
    if (it == fields.end() || !it->second.field) {
        return fallback;
    }
    if (const auto *val = std::get_if<PropertyValue>(&it->second.field->value)) {
        if (const auto *flag = std::get_if<bool>(val)) {
            return *flag;
        }
    }
    return fallback;
}

contracts::ShadowSpec BuildShadowSpec(const ShadowNodeBinding &binding, const std::string &owner,
                                      ThemeTokenResolver &tokens)
{
    std::map<Role, FieldBinding> fields;
    for (const auto &[role, field] : binding.node->fields) {
        fields.insert_or_assign(role, FieldBinding{&field, binding.origin});
    }

    const auto &blur_field =
        RequireField(fields, Role::Blur, binding.origin, binding.node->span, "blur", owner);
    const auto &color_field =
        RequireField(fields, Role::Color, binding.origin, binding.node->span, "color", owner);

    contracts::ShadowSpec spec;
    spec.offset_x = OptionalNum(fields, Role::OffsetX, tokens, 0.0);
    spec.offset_y = OptionalNum(fields, Role::OffsetY, tokens, 0.0);
    spec.blur = tokens.NumberField(*blur_field.field, blur_field.origin);
    spec.spread = OptionalNum(fields, Role::Spread, tokens, 0.0);
    spec.color = tokens.ColorField(*color_field.field, color_field.origin);
    spec.style = static_cast<contracts::ShadowStyle>(OptionalCode(fields, Role::ShadowStyle, 0));
    spec.inset = OptionalBool(fields, Role::Inset, false);
    return spec;
}

contracts::ThemeMaterial BuildMaterial(const MaterialAccumulator &acc,
                                       const ResolvedMaterialData &resolved,
                                       ThemeTokenResolver &tokens)
{
    const auto &fields = resolved.fields;
    const auto owner = "material '" + acc.name + "'";
    const auto req_num = [&](Role r, const char *n) {
        const auto &b = RequireField(fields, r, acc.origin, acc.span, n, owner);
        return tokens.NumberField(*b.field, b.origin);
    };
    const auto req_col = [&](Role r, const char *n) {
        const auto &b = RequireField(fields, r, acc.origin, acc.span, n, owner);
        return tokens.ColorField(*b.field, b.origin);
    };
    const auto &input_shape =
        RequireField(fields, Role::InputShape, acc.origin, acc.span, "inputShape", owner);

    contracts::ThemeMaterial out;
    out.name = acc.name;
    out.tint = req_col(Role::Tint, "tint");
    out.radius = req_num(Role::Radius, "radius");
    out.backdrop_blur = req_num(Role::Blur, "blur");
    out.border_width = req_num(Role::BorderWidth, "borderWidth");
    out.border = req_col(Role::Border, "border");
    out.input_shape = static_cast<contracts::ThemeInputShape>(input_shape.field->code.value());
    out.shadows.reserve(resolved.shadows.size());
    for (const auto &shadow : resolved.shadows) {
        out.shadows.push_back(BuildShadowSpec(shadow, owner, tokens));
    }
    return out;
}

contracts::ThemeDecoration BuildDecoration(const DecorationAccumulator &acc, const char *state_name,
                                           ThemeTokenResolver &tokens,
                                           const contracts::ThemeMaterial &window)
{
    const auto owner = std::string("decoration '") + state_name + "'";
    const auto &shape = RequireField(acc.fields, Role::Shape, acc.origin, acc.span, "shape", owner);
    if (!shape.field->code || *shape.field->code != 0) {
        ThemeError(acc.origin, acc.span, "Unsupported decoration shape in " + owner);
    }
    const auto &enabled =
        RequireField(acc.fields, Role::Enabled, acc.origin, acc.span, "enabled", owner);
    const auto &bw =
        RequireField(acc.fields, Role::BorderWidth, acc.origin, acc.span, "borderWidth", owner);
    const auto &border =
        RequireField(acc.fields, Role::Border, acc.origin, acc.span, "border", owner);
    const auto &sblur =
        RequireField(acc.fields, Role::ShadowBlur, acc.origin, acc.span, "shadowBlur", owner);
    const auto &sy =
        RequireField(acc.fields, Role::ShadowY, acc.origin, acc.span, "shadowY", owner);
    const auto &shadow =
        RequireField(acc.fields, Role::Shadow, acc.origin, acc.span, "shadow", owner);

    return {std::get<bool>(std::get<PropertyValue>(enabled.field->value)),
            window.radius,
            tokens.NumberField(*bw.field, bw.origin),
            tokens.ColorField(*border.field, border.origin),
            tokens.NumberField(*sblur.field, sblur.origin),
            tokens.NumberField(*sy.field, sy.origin),
            tokens.ColorField(*shadow.field, shadow.origin)};
}

ThemeTokens ApplyPaletteTokenOverrides(const ThemeTokens &base_tokens,
                                       const MergedThemePalette &palette)
{
    ThemeTokens tokens = base_tokens;
    for (const auto &entry : palette.token_overrides) {
        const auto name = ThemeText(*entry.node, Role::Name);
        const auto found = tokens.find(name);
        if (found == tokens.end() || found->second.node->strategy != entry.node->strategy) {
            ThemeError(entry.origin, entry.node->span,
                       "Invalid palette token override (missing or type mismatch): " + name);
        }
        found->second = entry;
    }
    return tokens;
}
} // namespace

std::map<std::string, MergedThemePalette, std::less<>>
CollectMergedPalettes(std::span<const ThemeLayerView> chain)
{
    std::map<std::string, MergedThemePalette, std::less<>> palettes;
    palettes.emplace("dark", MergedThemePalette{"dark",
                                                contracts::ThemePolarity::Dark,
                                                contracts::ThemeContrast::Normal,
                                                true,
                                                true,
                                                {},
                                                {}});

    for (const auto &layer : chain) {
        for (const auto &node : layer.root->children) {
            if (node.strategy != Strategy::ThemePalette) {
                continue;
            }
            const auto scheme = ThemeText(node, Role::Scheme);
            if (!contracts::IsPaletteIdentifier(scheme)) {
                ThemeError(layer.origin, node.span, "Invalid palette identifier: " + scheme);
            }
            auto &target = palettes[scheme];
            if (target.id.empty()) {
                target.id = scheme;
            }
            if (const auto pol = OptionalThemeCode(node, Role::Polarity)) {
                target.polarity = static_cast<contracts::ThemePolarity>(*pol);
                target.has_polarity = true;
            } else if (!target.has_polarity) {
                target.polarity = scheme == "light" ? contracts::ThemePolarity::Light
                                                    : contracts::ThemePolarity::Dark;
            }
            if (const auto con = OptionalThemeCode(node, Role::Contrast)) {
                target.contrast = static_cast<contracts::ThemeContrast>(*con);
                target.has_contrast = true;
            }
            for (const auto &child : node.children) {
                if (IsThemeTokenNode(child)) {
                    target.token_overrides.push_back({&child, layer.origin});
                } else if (child.strategy == Strategy::ThemeMaterial) {
                    target.material_overrides.push_back({&child, layer.origin});
                }
            }
        }
    }
    return palettes;
}

void ValidateMergedPalettes(std::span<const ThemeLayerView> chain, const ThemeTokens &base_tokens,
                            const std::map<std::string, MergedThemePalette, std::less<>> &palettes)
{
    std::set<std::string, std::less<>> base_materials;
    for (const auto &layer : chain) {
        for (const auto &node : layer.root->children) {
            if (node.strategy == Strategy::ThemeMaterial) {
                base_materials.insert(ThemeText(node, Role::Name));
            }
        }
    }

    for (const auto &[scheme, palette] : palettes) {
        for (const auto &entry : palette.token_overrides) {
            const auto name = ThemeText(*entry.node, Role::Name);
            const auto found = base_tokens.find(name);
            if (found == base_tokens.end() ||
                found->second.node->strategy != entry.node->strategy) {
                ThemeError(entry.origin, entry.node->span,
                           "Invalid palette token override (missing or type mismatch): " + name);
            }
        }
        for (const auto &entry : palette.material_overrides) {
            const auto name = ThemeText(*entry.node, Role::Name);
            if (!base_materials.contains(name)) {
                ThemeError(entry.origin, entry.node->span,
                           "Palette material override references unknown material: " + name);
            }
            if (OptionalThemeText(*entry.node, Role::Extends)) {
                ThemeError(entry.origin, entry.node->span,
                           "Palette material override cannot declare extends: " + name);
            }
        }
    }
}

contracts::ThemeSnapshot BuildThemeAppearance(std::span<const ThemeLayerView> chain,
                                              const ThemeTokens &base_tokens,
                                              const MergedThemePalette &palette)
{
    const auto &leaf = chain.back();
    ThemeTokens resolved_tokens = ApplyPaletteTokenOverrides(base_tokens, palette);
    ThemeTokenResolver tokens(leaf.catalog, leaf.origin, std::move(resolved_tokens));

    contracts::ThemeSnapshot out;
    out.schema_version = 5;
    out.id = leaf.id;
    out.name = leaf.name;
    out.color_scheme = palette.id;
    out.polarity = palette.polarity;
    out.contrast = palette.contrast;
    out.icon_theme = "prism-default";
    for (const auto &layer : chain) {
        if (!layer.icon_theme.empty()) {
            out.icon_theme = layer.icon_theme;
        }
    }
    if (!ThemeIdentifier(out.icon_theme)) {
        ThemeError(leaf.origin, leaf.root->span, "Invalid icon theme ID: " + out.icon_theme);
    }
    tokens.Append(out);

    std::map<std::string, MaterialAccumulator, std::less<>> materials;
    std::array<DecorationAccumulator, 3> decorations{};
    for (const auto &layer : chain) {
        for (const auto &node : layer.root->children) {
            if (node.strategy == Strategy::ThemeMaterial) {
                const auto name = ThemeText(node, Role::Name);
                auto &acc = materials[name];
                if (acc.name.empty()) {
                    acc.name = name;
                }
                MergeMaterialFields(acc, node, layer.origin, true);
            } else if (node.strategy == Strategy::ThemeDecoration) {
                const auto state = ThemeCode(node, Role::State);
                if (state >= decorations.size()) {
                    ThemeError(layer.origin, node.span, "Invalid theme decoration state");
                }
                auto &acc = decorations[state];
                acc.present = true;
                acc.span = node.span;
                acc.origin = layer.origin;
                for (const auto &[role, field] : node.fields) {
                    if (role == Role::State) {
                        continue;
                    }
                    acc.fields.insert_or_assign(role, FieldBinding{&field, layer.origin});
                }
            }
        }
    }

    for (const auto &entry : palette.material_overrides) {
        const auto name = ThemeText(*entry.node, Role::Name);
        const auto it = materials.find(name);
        if (it == materials.end()) {
            ThemeError(entry.origin, entry.node->span,
                       "Palette material override references unknown material: " + name);
        }
        MergeMaterialFields(it->second, *entry.node, entry.origin, false);
    }

    for (const auto *required : {"window", "panel", "card", "control"}) {
        if (!materials.contains(required)) {
            ThemeError(leaf.origin, leaf.root->span,
                       "Missing semantic material: " + std::string(required));
        }
    }

    out.materials.reserve(materials.size());
    for (const auto &[name, acc] : materials) {
        std::set<std::string> visiting;
        const auto resolved_fields = ResolveMaterialFields(name, materials, visiting, 0);
        out.materials.push_back(BuildMaterial(acc, resolved_fields, tokens));
    }

    const auto *window = contracts::FindThemeMaterial(out, "window");
    constexpr std::array<const char *, 3> kStateNames = {"normal", "focused", "fullscreen"};
    const std::array<contracts::ThemeDecoration *, 3> targets = {&out.normal, &out.focused,
                                                                 &out.fullscreen};
    for (std::size_t i = 0; i < decorations.size(); ++i) {
        if (!decorations[i].present) {
            ThemeError(leaf.origin, leaf.root->span,
                       std::string("Theme missing decoration state: ") + kStateNames[i]);
        }
        *targets[i] = BuildDecoration(decorations[i], kStateNames[i], tokens, *window);
    }

    try {
        contracts::ValidateThemeAppearance(out);
    } catch (const std::invalid_argument &error) {
        ThemeError(leaf.origin, leaf.root->span, error.what());
    }
    return out;
}
} // namespace prism::runtime
