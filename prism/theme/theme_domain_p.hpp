#pragma once
#include "prism/runtime/theme_domain_handler.hpp"
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::runtime {
struct ThemeTokenEntry {
    const BoundDomain *node{};
    SourceOrigin origin;
};

using ThemeTokens = std::map<std::string, ThemeTokenEntry, std::less<>>;

struct MergedThemePalette {
    std::string id;
    contracts::ThemePolarity polarity{contracts::ThemePolarity::Dark};
    contracts::ThemeContrast contrast{contracts::ThemeContrast::Normal};
    bool has_polarity{false};
    bool has_contrast{false};
    std::vector<ThemeTokenEntry> token_overrides;
    std::vector<ThemeTokenEntry> material_overrides;
};

struct ThemeLayerView {
    const BoundDomain *root{};
    CatalogLease catalog;
    SourceOrigin origin;
    std::string id;
    std::string name;
    std::optional<std::string> extends_id;
    std::string motion_id;
    std::string icon_theme;
};

const BoundDomainField &ThemeField(const BoundDomain &, DomainFieldRole);
const BoundDomainField *FindThemeField(const BoundDomain &, DomainFieldRole);
std::string ThemeText(const BoundDomain &, DomainFieldRole);
std::optional<std::string> OptionalThemeText(const BoundDomain &, DomainFieldRole);
unsigned ThemeCode(const BoundDomain &, DomainFieldRole);
std::optional<unsigned> OptionalThemeCode(const BoundDomain &, DomainFieldRole);
bool ThemeIdentifier(std::string_view);
bool IsThemeTokenNode(const BoundDomain &);
[[noreturn]] void ThemeError(const SourceOrigin &, SourceSpan, std::string);

class ThemeTokenResolver {
public:
    ThemeTokenResolver(CatalogLease, SourceOrigin, ThemeTokens);
    PropertyValue Resolve(std::string_view name, SourceSpan, std::size_t depth = 0);
    double NumberField(const BoundDomainField &, const SourceOrigin &);
    contracts::Color ColorField(const BoundDomainField &, const SourceOrigin &);
    std::string StringField(const BoundDomainField &, const SourceOrigin &);
    void Append(contracts::ThemeSnapshot &);

private:
    CatalogLease catalog_;
    SourceOrigin origin_;
    ThemeTokens tokens_;
    std::set<std::string> visiting_;
    std::map<std::string, PropertyValue> values_;
    PropertyValue Value(const BoundDomainField &, StoredValueType, const SourceOrigin &,
                        std::size_t depth = 0);
    contracts::Gradient ResolveGradient(const ThemeTokenEntry &entry);
};

std::map<std::string, MergedThemePalette, std::less<>>
CollectMergedPalettes(std::span<const ThemeLayerView> chain);

void ValidateMergedPalettes(std::span<const ThemeLayerView> chain, const ThemeTokens &base_tokens,
                            const std::map<std::string, MergedThemePalette, std::less<>> &palettes);

contracts::ThemeSnapshot BuildThemeAppearance(std::span<const ThemeLayerView> chain,
                                              const ThemeTokens &base_tokens,
                                              const MergedThemePalette &palette);
} // namespace prism::runtime
