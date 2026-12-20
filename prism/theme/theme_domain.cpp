#include "domain_retention_p.hpp"
#include "theme_domain_p.hpp"
#include <set>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
std::uint64_t ThemeDefinition::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    auto bytes = sizeof(ThemeDefinition) + Text(id_) + Text(motion_id_) + Text(origin_.uri);
    if (root_) {
        bytes += shared_bytes + BoundDomainRetainedBytes(*root_);
    }
    for (const auto &[scheme, theme] : appearances_) {
        bytes += sizeof(decltype(appearances_)::value_type) + map_node_bytes + Appearance(theme);
    }
    return bytes;
}

namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;

bool Token(const BoundDomain &node)
{
    return node.strategy == Strategy::ThemeNumber || node.strategy == Strategy::ThemeColor ||
           node.strategy == Strategy::ThemeGradient;
}

ThemeTokens BaseTokens(const BoundDomain &root, const SourceOrigin &origin)
{
    ThemeTokens tokens;
    for (const auto &node : root.children) {
        if (!Token(node)) {
            continue;
        }
        const auto name = ThemeText(node, Role::Name);
        if (!ThemeIdentifier(name) || !tokens.emplace(name, &node).second) {
            ThemeError(origin, node.span, "Invalid or duplicate theme token: " + name);
        }
    }
    if (tokens.size() > 384) {
        ThemeError(origin, root.span, "Theme token budget exceeded");
    }
    return tokens;
}

ThemeTokens Overlay(const ThemeTokens &base, const BoundDomain &palette, const SourceOrigin &origin)
{
    auto tokens = base;
    std::set<std::string> overrides;
    for (const auto &node : palette.children) {
        const auto name = ThemeText(node, Role::Name);
        const auto found = base.find(name);
        if (!Token(node) || found == base.end() || found->second->strategy != node.strategy ||
            !overrides.insert(name).second) {
            ThemeError(origin, node.span, "Invalid or duplicate palette override: " + name);
        }
        tokens[name] = &node;
    }
    return tokens;
}
} // namespace

const std::string &ThemeDefinition::Id() const
{
    return id_;
}

const std::string &ThemeDefinition::MotionId() const
{
    return motion_id_;
}

BoundDomainLease ThemeDefinition::Root() const
{
    return root_;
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
    definition.motion_id_ = ThemeText(*definition.root_, Role::Motion);
    if (!ThemeIdentifier(definition.id_) || !ThemeIdentifier(definition.motion_id_)) {
        ThemeError(origin_, definition.root_->span, "Invalid theme or MotionSet package ID");
    }

    const auto &syntax = *definition.root_;
    const auto base = BaseTokens(syntax, origin_);
    definition.appearances_.emplace(0,
                                    ThemeAppearance(syntax, definition.catalog_, origin_, base, 0));
    std::set<unsigned> schemes;
    for (const auto &palette : syntax.children) {
        if (palette.strategy != Strategy::ThemePalette) {
            continue;
        }
        const auto scheme = ThemeCode(palette, Role::Scheme);
        if (scheme > 1 || !schemes.insert(scheme).second) {
            ThemeError(origin_, palette.span, "Invalid or duplicate theme palette");
        }
        definition.appearances_.insert_or_assign(
            scheme, ThemeAppearance(syntax, definition.catalog_, origin_,
                                    Overlay(base, palette, origin_), scheme));
    }
    return definition;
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
    if (scheme != "dark" && scheme != "light") {
        ThemeError(origin, span, "Unsupported theme color scheme");
    }
    const auto appearance = definition.appearances_.find(scheme == "dark" ? 0 : 1);
    if (appearance == definition.appearances_.end()) {
        ThemeError(origin, span, "Theme has no light palette");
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
} // namespace prism::runtime
