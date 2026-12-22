#include "domain_retention_p.hpp"
#include "theme_domain_p.hpp"
#include <set>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
std::uint64_t ThemeDefinition::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    auto bytes = sizeof(ThemeDefinition) + Text(id_) + Text(name_) + Text(motion_id_) +
                 Text(icon_theme_) + Text(origin_.uri);
    if (extends_id_) {
        bytes += Text(*extends_id_);
    }
    if (root_) {
        bytes += shared_bytes + BoundDomainRetainedBytes(*root_);
    }
    for (const auto &[scheme, theme] : appearances_) {
        bytes += sizeof(decltype(appearances_)::value_type) + map_node_bytes + Text(scheme) +
                 Appearance(theme);
    }
    return bytes;
}

namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;

void ValidateLayerUniqueness(const BoundDomain &root, const SourceOrigin &origin)
{
    std::set<std::string> tokens;
    std::set<std::string> palettes;
    std::set<std::string> materials;
    std::set<unsigned> decorations;

    for (const auto &node : root.children) {
        if (IsThemeTokenNode(node)) {
            const auto name = ThemeText(node, Role::Name);
            if (!ThemeIdentifier(name) || !tokens.insert(name).second) {
                ThemeError(origin, node.span, "Invalid or duplicate theme token: " + name);
            }
            continue;
        }
        if (node.strategy == Strategy::ThemePalette) {
            const auto scheme = ThemeText(node, Role::Scheme);
            if (!contracts::IsPaletteIdentifier(scheme) || !palettes.insert(scheme).second) {
                ThemeError(origin, node.span, "Invalid or duplicate theme palette: " + scheme);
            }
            std::set<std::string> palette_tokens;
            std::set<std::string> palette_materials;
            for (const auto &child : node.children) {
                const auto name = ThemeText(child, Role::Name);
                if (IsThemeTokenNode(child)) {
                    if (!ThemeIdentifier(name) || !palette_tokens.insert(name).second) {
                        ThemeError(origin, child.span,
                                   "Invalid or duplicate palette token override: " + name);
                    }
                } else if (child.strategy == Strategy::ThemeMaterial) {
                    if (!ThemeIdentifier(name) || !palette_materials.insert(name).second) {
                        ThemeError(origin, child.span,
                                   "Invalid or duplicate palette material override: " + name);
                    }
                }
            }
            continue;
        }
        if (node.strategy == Strategy::ThemeMaterial) {
            const auto name = ThemeText(node, Role::Name);
            if (!ThemeIdentifier(name) || !materials.insert(name).second) {
                ThemeError(origin, node.span, "Invalid or duplicate theme material: " + name);
            }
            continue;
        }
        if (node.strategy == Strategy::ThemeDecoration) {
            const auto state = ThemeCode(node, Role::State);
            if (state >= 3 || !decorations.insert(state).second) {
                ThemeError(origin, node.span, "Invalid or duplicate theme decoration");
            }
        }
    }
}

ThemeTokens MergeBaseTokens(std::span<const ThemeLayerView> chain)
{
    ThemeTokens tokens;
    for (const auto &layer : chain) {
        for (const auto &node : layer.root->children) {
            if (!IsThemeTokenNode(node)) {
                continue;
            }
            const auto name = ThemeText(node, Role::Name);
            auto [it, inserted] = tokens.emplace(name, ThemeTokenEntry{&node, layer.origin});
            if (!inserted) {
                if (it->second.node->strategy != node.strategy) {
                    ThemeError(layer.origin, node.span,
                               "Theme inheritance token type mismatch: " + name);
                }
                it->second = ThemeTokenEntry{&node, layer.origin};
            }
        }
    }
    if (tokens.size() > contracts::kMaxThemeTokens) {
        ThemeError(chain.back().origin, chain.back().root->span, "Theme token budget exceeded");
    }
    return tokens;
}

std::vector<ThemeLayerView> MakeLayerViews(std::span<const ThemeDefinition *const> chain,
                                           const SourceOrigin &fallback_origin)
{
    if (chain.empty()) {
        ThemeError(fallback_origin, {}, "Theme inheritance chain is empty");
    }
    if (chain.size() > 8) {
        ThemeError(fallback_origin, {}, "Theme inheritance depth exceeded");
    }
    std::vector<ThemeLayerView> views;
    views.reserve(chain.size());
    for (std::size_t i = 0; i < chain.size(); ++i) {
        const auto *def = chain[i];
        if (!def || !def->Root()) {
            ThemeError(fallback_origin, {}, "Theme definition in chain is not prepared");
        }
        if (i == 0 && def->ExtendsId()) {
            ThemeError(def->Origin(), def->Root()->span,
                       "Root theme in chain cannot require another base theme");
        }
        if (i > 0 && (!def->ExtendsId() || *def->ExtendsId() != chain[i - 1]->Id())) {
            ThemeError(def->Origin(), def->Root()->span,
                       "Broken theme inheritance chain for: " + def->Id());
        }
        views.push_back({def->Root().get(), nullptr, def->Origin(), def->Id(), def->Name(),
                         def->ExtendsId(), def->MotionId(), def->IconTheme()});
    }
    return views;
}
} // namespace

const std::string &ThemeDefinition::Id() const
{
    return id_;
}

const std::string &ThemeDefinition::Name() const
{
    return name_;
}

const std::optional<std::string> &ThemeDefinition::ExtendsId() const
{
    return extends_id_;
}

const std::string &ThemeDefinition::MotionId() const
{
    return motion_id_;
}

const std::string &ThemeDefinition::IconTheme() const
{
    return icon_theme_;
}

BoundDomainLease ThemeDefinition::Root() const
{
    return root_;
}

const SourceOrigin &ThemeDefinition::Origin() const
{
    return origin_;
}

std::vector<ThemePaletteMeta> ThemeDefinition::Palettes() const
{
    std::vector<ThemePaletteMeta> result;
    result.reserve(appearances_.size());
    for (const auto &[id, snap] : appearances_) {
        result.push_back({id, snap.polarity, snap.contrast});
    }
    return result;
}

ThemeDomainHandler::ThemeDomainHandler(SourceOrigin origin) : origin_(std::move(origin))
{
}

ThemeDefinition ThemeDomainHandler::Lower(BoundDomainLease root, CatalogLease catalog) const
{
    if (!root || !catalog || root->strategy != Strategy::Theme) {
        ThemeError(origin_, root ? root->span : SourceSpan{}, "Expected a registered theme root");
    }

    ThemeDefinition definition;
    definition.root_ = std::move(root);
    definition.catalog_ = std::move(catalog);
    definition.origin_ = origin_;
    definition.id_ = ThemeText(*definition.root_, Role::Id);
    definition.name_ = ThemeText(*definition.root_, Role::Name);
    definition.extends_id_ = OptionalThemeText(*definition.root_, Role::Extends);
    definition.motion_id_ = OptionalThemeText(*definition.root_, Role::Motion).value_or("");
    definition.icon_theme_ = OptionalThemeText(*definition.root_, Role::IconTheme).value_or("");

    const auto span = definition.root_->span;
    if (!ThemeIdentifier(definition.id_)) {
        ThemeError(origin_, span, "Invalid theme package ID");
    }
    if (definition.extends_id_) {
        if (!ThemeIdentifier(*definition.extends_id_) ||
            *definition.extends_id_ == definition.id_) {
            ThemeError(origin_, span, "Invalid theme extends target");
        }
    } else if (definition.motion_id_.empty()) {
        ThemeError(origin_, span, "Standalone theme must declare a MotionSet package ID");
    }
    if (!definition.motion_id_.empty() && !ThemeIdentifier(definition.motion_id_)) {
        ThemeError(origin_, span, "Invalid MotionSet package ID");
    }
    if (!definition.icon_theme_.empty() && !ThemeIdentifier(definition.icon_theme_)) {
        ThemeError(origin_, span, "Invalid icon theme package ID");
    }

    ValidateLayerUniqueness(*definition.root_, origin_);

    if (!definition.extends_id_) {
        const ThemeLayerView view{definition.root_.get(), definition.catalog_,
                                  definition.origin_,     definition.id_,
                                  definition.name_,       definition.extends_id_,
                                  definition.motion_id_,  definition.icon_theme_};
        const std::array<ThemeLayerView, 1> single{view};
        const auto base_tokens = MergeBaseTokens(single);
        const auto palettes = CollectMergedPalettes(single);
        for (const auto &[scheme, palette] : palettes) {
            definition.appearances_.insert_or_assign(
                scheme, BuildThemeAppearance(single, base_tokens, palette));
        }
    }
    return definition;
}

ThemeChainMeta ThemeDomainHandler::InspectChain(std::span<const ThemeDefinition *const> chain) const
{
    auto views = MakeLayerViews(chain, origin_);
    views.back().catalog = chain.back()->catalog_;
    const auto base_tokens = MergeBaseTokens(views);
    const auto palettes = CollectMergedPalettes(views);
    ValidateMergedPalettes(views, base_tokens, palettes);

    ThemeChainMeta meta;
    meta.id = views.back().id;
    meta.name = views.back().name;
    meta.extends_id = views.back().extends_id;
    meta.icon_theme = "prism-default";
    for (const auto &layer : views) {
        if (!layer.motion_id.empty()) {
            meta.motion_id = layer.motion_id;
        }
        if (!layer.icon_theme.empty()) {
            meta.icon_theme = layer.icon_theme;
        }
    }
    meta.palettes.reserve(palettes.size());
    for (const auto &[id, pal] : palettes) {
        meta.palettes.push_back({id, pal.polarity, pal.contrast});
    }
    return meta;
}

contracts::ThemeSnapshot ThemeDomainHandler::Compile(const ThemeDefinition &definition,
                                                     std::uint64_t generation,
                                                     std::string_view scheme,
                                                     const contracts::MotionSet *motion) const
{
    if (!definition.root_) {
        ThemeError(origin_, {}, "Theme definition is not prepared");
    }
    const auto &origin = definition.origin_;
    const auto span = definition.root_->span;
    if (definition.extends_id_) {
        ThemeError(origin, span,
                   "Derived theme '" + definition.id_ +
                       "' requires CompileChain with its base theme '" + *definition.extends_id_ +
                       "'");
    }
    if (!contracts::IsPaletteIdentifier(scheme)) {
        ThemeError(origin, span, "Invalid theme color scheme identifier");
    }
    const auto appearance = definition.appearances_.find(scheme);
    if (appearance == definition.appearances_.end()) {
        ThemeError(origin, span, "Theme has no palette named '" + std::string(scheme) + "'");
    }
    if (!motion || motion->id != definition.motion_id_) {
        ThemeError(origin, span, "The declared MotionSet must be resolved before theme submission");
    }

    auto out = appearance->second;
    out.generation = generation;
    out.motion = *motion;
    try {
        contracts::ValidateTheme(out);
    } catch (const std::invalid_argument &error) {
        ThemeError(origin, span, error.what());
    }
    return out;
}

contracts::ThemeSnapshot
ThemeDomainHandler::CompileChain(std::span<const ThemeDefinition *const> chain,
                                 std::uint64_t generation, std::string_view scheme,
                                 const contracts::MotionSet *motion) const
{
    auto views = MakeLayerViews(chain, origin_);
    views.back().catalog = chain.back()->catalog_;

    const auto &leaf = views.back();
    if (!contracts::IsPaletteIdentifier(scheme)) {
        ThemeError(leaf.origin, leaf.root->span, "Invalid theme color scheme identifier");
    }

    std::string effective_motion;
    for (const auto &layer : views) {
        if (!layer.motion_id.empty()) {
            effective_motion = layer.motion_id;
        }
    }
    if (!motion || motion->id != effective_motion) {
        ThemeError(leaf.origin, leaf.root->span,
                   "The declared MotionSet must be resolved before theme submission");
    }

    const auto base_tokens = MergeBaseTokens(views);
    const auto palettes = CollectMergedPalettes(views);
    ValidateMergedPalettes(views, base_tokens, palettes);
    const auto found = palettes.find(scheme);
    if (found == palettes.end()) {
        ThemeError(leaf.origin, leaf.root->span,
                   "Theme has no palette named '" + std::string(scheme) + "'");
    }

    auto out = BuildThemeAppearance(views, base_tokens, found->second);
    out.generation = generation;
    out.motion = *motion;
    try {
        contracts::ValidateTheme(out);
    } catch (const std::invalid_argument &error) {
        ThemeError(leaf.origin, leaf.root->span, error.what());
    }
    return out;
}
} // namespace prism::runtime
