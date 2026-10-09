#pragma once
#include "prism/runtime/dsl_catalog.hpp"
#include <array>

namespace prism::runtime {
// An installed node retains resolved slot descriptors and their owning immutable catalog.
// Neither AST nor source/module lookups enter Scene updates or rendering.
class NodePropertyContract {
public:
    NodePropertyContract(CatalogLease catalog, TypeId type);
    const PropertyDescriptor *Property(DslProperty slot) const noexcept;
    bool Validate(DslProperty slot, const PropertyValue &value) const;
    bool SupportsState(DslProperty slot) const;
    bool SupportsTransition(DslProperty slot) const;
    CatalogLease Catalog() const;
    TypeId Type() const noexcept;

private:
    CatalogLease catalog_;
    TypeId type_;
    std::array<const PropertyDescriptor *, static_cast<unsigned>(DslProperty::Last) + 1> slots_{};
    std::array<const PropertyBounds *, static_cast<unsigned>(DslProperty::Last) + 1> bounds_{};
};
} // namespace prism::runtime
