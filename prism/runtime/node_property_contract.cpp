#include "prism/runtime/node_property_contract.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
NodePropertyContract::NodePropertyContract(CatalogLease catalog, TypeId type)
    : catalog_(std::move(catalog)), type_(type)
{
    const auto *descriptor = catalog_ ? catalog_->FindType(type_) : nullptr;
    if (!descriptor) {
        throw std::invalid_argument("Node property contract requires an owned catalog type");
    }
    for (const auto &key : descriptor->properties) {
        const auto *property = catalog_->FindProperty(key);
        if (property->target) {
            slots_[static_cast<unsigned>(*property->target)] = property;
        }
    }
    for (const auto &bound : descriptor->bounds) {
        const auto *property = catalog_->FindProperty(bound.property);
        if (property->target) {
            bounds_[static_cast<unsigned>(*property->target)] = &bound;
        }
    }
}

const PropertyDescriptor *NodePropertyContract::Property(DslProperty slot) const noexcept
{
    const auto index = static_cast<unsigned>(slot);
    return index < slots_.size() ? slots_[index] : nullptr;
}

bool NodePropertyContract::Validate(DslProperty slot, const PropertyValue &value) const
{
    const auto *property = Property(slot);
    if (!property || !ValidPropertyValue(*property, value)) {
        return false;
    }
    const auto &bound = bounds_[static_cast<unsigned>(slot)];
    const auto *number = std::get_if<double>(&value);
    return !bound || (number && *number >= bound->minimum && *number <= bound->maximum);
}

bool NodePropertyContract::SupportsState(DslProperty slot) const
{
    const auto *property = Property(slot);
    const auto kind = catalog_->FindType(type_)->kind;
    return property && std::find(property->state_kinds.begin(), property->state_kinds.end(),
                                 kind) != property->state_kinds.end();
}

bool NodePropertyContract::SupportsTransition(DslProperty slot) const
{
    const auto *property = Property(slot);
    const auto kind = catalog_->FindType(type_)->kind;
    return property &&
           std::find(property->transition_kinds.begin(), property->transition_kinds.end(), kind) !=
               property->transition_kinds.end();
}

CatalogLease NodePropertyContract::Catalog() const
{
    return catalog_;
}

TypeId NodePropertyContract::Type() const noexcept
{
    return type_;
}
} // namespace prism::runtime
