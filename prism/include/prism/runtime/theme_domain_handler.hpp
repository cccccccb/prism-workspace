#pragma once
#include "prism/contracts/theme.hpp"
#include "prism/runtime/domain_binder.hpp"
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::runtime {
class ThemeDomainHandler;

struct ThemePaletteMeta {
    std::string id;
    contracts::ThemePolarity polarity{contracts::ThemePolarity::Dark};
    contracts::ThemeContrast contrast{contracts::ThemeContrast::Normal};
    bool operator==(const ThemePaletteMeta &) const = default;
};

struct ThemeChainMeta {
    std::string id;
    std::string name;
    std::optional<std::string> extends_id;
    std::string motion_id;
    std::string icon_theme;
    std::vector<ThemePaletteMeta> palettes;
};

// Pure immutable preparation result: owns references, catalog and (for standalone themes)
// pre-validated appearances. Derived themes (with extends) are resolved via CompileChain.
class ThemeDefinition {
public:
    const std::string &Id() const;
    const std::string &Name() const;
    const std::optional<std::string> &ExtendsId() const;
    const std::string &MotionId() const;
    const std::string &IconTheme() const;
    BoundDomainLease Root() const;
    const SourceOrigin &Origin() const;
    std::vector<ThemePaletteMeta> Palettes() const;
    std::uint64_t RetainedBytes() const noexcept;

private:
    BoundDomainLease root_;
    CatalogLease catalog_;
    SourceOrigin origin_;
    std::string id_, name_, motion_id_, icon_theme_;
    std::optional<std::string> extends_id_;
    std::map<std::string, contracts::ThemeSnapshot, std::less<>> appearances_;
    friend class ThemeDomainHandler;
};

class ThemeDomainHandler {
public:
    explicit ThemeDomainHandler(SourceOrigin);
    ThemeDefinition Lower(BoundDomainLease, CatalogLease) const;
    ThemeChainMeta InspectChain(std::span<const ThemeDefinition *const> chain) const;
    contracts::ThemeSnapshot Compile(const ThemeDefinition &, std::uint64_t generation,
                                     std::string_view scheme,
                                     const contracts::MotionSet *motion) const;
    contracts::ThemeSnapshot CompileChain(std::span<const ThemeDefinition *const> chain,
                                          std::uint64_t generation, std::string_view scheme,
                                          const contracts::MotionSet *motion) const;

private:
    SourceOrigin origin_;
};
} // namespace prism::runtime
