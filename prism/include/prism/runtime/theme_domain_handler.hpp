#pragma once
#include "prism/contracts/theme.hpp"
#include "prism/runtime/domain_binder.hpp"
#include <map>
#include <string>
#include <string_view>

namespace prism::runtime {
class ThemeDomainHandler;

// Pure immutable preparation result: owns references, catalog and validated appearances.
// A complete ThemeSnapshot is only produced after the actual MotionSet is supplied.
class ThemeDefinition {
public:
    const std::string &Id() const;
    const std::string &MotionId() const;
    BoundDomainLease Root() const;
    std::uint64_t RetainedBytes() const noexcept;

private:
    BoundDomainLease root_;
    CatalogLease catalog_;
    SourceOrigin origin_;
    std::string id_, motion_id_;
    std::map<unsigned, contracts::ThemeSnapshot> appearances_;
    friend class ThemeDomainHandler;
};

class ThemeDomainHandler {
public:
    explicit ThemeDomainHandler(SourceOrigin);
    ThemeDefinition Lower(BoundDomainLease, CatalogLease) const;
    contracts::ThemeSnapshot Compile(const ThemeDefinition &, std::uint64_t generation,
                                     std::string_view scheme,
                                     const contracts::MotionSet *motion) const;

private:
    SourceOrigin origin_;
};
} // namespace prism::runtime
