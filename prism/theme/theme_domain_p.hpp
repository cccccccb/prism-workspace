#pragma once
#include "prism/runtime/theme_domain_handler.hpp"
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace prism::runtime {
using ThemeTokens = std::map<std::string, const BoundDomain *>;
const BoundDomainField &ThemeField(const BoundDomain &, DomainFieldRole);
std::string ThemeText(const BoundDomain &, DomainFieldRole);
unsigned ThemeCode(const BoundDomain &, DomainFieldRole);
bool ThemeIdentifier(std::string_view);
[[noreturn]] void ThemeError(const SourceOrigin &, SourceSpan, std::string);

class ThemeTokenResolver {
public:
    ThemeTokenResolver(CatalogLease, SourceOrigin, ThemeTokens);
    PropertyValue Resolve(std::string_view name, SourceSpan, std::size_t depth = 0);
    double Number(const BoundDomain &, DomainFieldRole);
    contracts::Color Color(const BoundDomain &, DomainFieldRole);
    void Append(contracts::ThemeSnapshot &);

private:
    CatalogLease catalog_;
    SourceOrigin origin_;
    ThemeTokens tokens_;
    std::set<std::string> visiting_;
    std::map<std::string, PropertyValue> values_;
    PropertyValue Value(const BoundDomainField &, StoredValueType, std::size_t depth = 0);
};

contracts::ThemeSnapshot ThemeAppearance(const BoundDomain &, CatalogLease, SourceOrigin,
                                         ThemeTokens, unsigned scheme);
} // namespace prism::runtime
