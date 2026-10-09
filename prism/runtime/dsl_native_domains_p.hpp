#pragma once
#include "prism/runtime/dsl_domain_catalog.hpp"
#include <span>

namespace prism::runtime {
class CatalogBuilder;
const DomainDescriptor &NativeDomainDescriptor(DomainStrategy);
std::span<const unsigned> NativeDomainCodes(DomainFieldRole);
void RegisterStandardDomains(CatalogBuilder &);
const DomainDescriptor &NativeThemeDomainDescriptor(DomainStrategy);
void RegisterStandardThemeDomains(CatalogBuilder &);
const DomainDescriptor &NativeMotionDomainDescriptor(DomainStrategy);
void RegisterStandardMotionDomains(CatalogBuilder &);
} // namespace prism::runtime
