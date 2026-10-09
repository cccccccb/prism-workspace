#include "prism/runtime/dsl_catalog.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace prism::runtime {
namespace {
template <typename Map, typename Key> auto Lookup(const Map &map, const Key &key)
{
    const auto found = map.find(key);
    return found == map.end() ? typename Map::mapped_type{} : found->second;
}
} // namespace

const PropertyDescriptor *FrozenCatalog::FindProperty(TypeId type, std::string_view name) const
{
    const auto *descriptor = FindType(type);
    if (descriptor) {
        for (const auto &key : descriptor->properties) {
            const auto *property = FindProperty(key);
            if (property->name == name) {
                return property;
            }
        }
    }
    return nullptr;
}

CatalogError::CatalogError(CatalogErrorCode code, std::string message)
    : std::runtime_error(std::move(message)), code_(code)
{
}

CatalogErrorCode CatalogError::Code() const noexcept
{
    return code_;
}

const PropertyDescriptor *FrozenCatalog::FindProperty(PropertyId id) const
{
    return id && id.value <= properties_.size() ? &properties_[id.value - 1] : nullptr;
}

const PropertyDescriptor *FrozenCatalog::FindProperty(const PropertyKey &key) const
{
    return FindProperty(Identity(key));
}

const PropertyDescriptor *FrozenCatalog::FindProperty(std::string_view name) const
{
    return FindProperty(Lookup(unique_properties_, name));
}

const PropertyDescriptor *FrozenCatalog::FindProperty(DslProperty target) const
{
    return FindProperty(Lookup(native_properties_, target));
}

const PropertyDescriptor *FrozenCatalog::FindProperty(const ModuleId &module,
                                                      std::string_view name) const
{
    return FindProperty(Lookup(property_names_, std::make_pair(module, std::string(name))));
}

const TypeDescriptor *FrozenCatalog::FindType(TypeId id) const
{
    return id && id.value <= types_.size() ? &types_[id.value - 1] : nullptr;
}

const TypeDescriptor *FrozenCatalog::FindType(const TypeKey &key) const
{
    return FindType(Identity(key));
}

const TypeDescriptor *FrozenCatalog::FindType(std::string_view name) const
{
    return FindType(Lookup(unique_types_, name));
}

const TypeDescriptor *FrozenCatalog::FindType(const ModuleId &module, std::string_view name) const
{
    return FindType(Lookup(type_names_, std::make_pair(module, std::string(name))));
}

PropertyId FrozenCatalog::Identity(const PropertyKey &key) const
{
    return Lookup(property_ids_, key);
}

TypeId FrozenCatalog::Identity(const TypeKey &key) const
{
    return Lookup(type_ids_, key);
}

bool FrozenCatalog::Allows(TypeId type, PropertyId property) const
{
    const auto *component = FindType(type);
    const auto *descriptor = FindProperty(property);
    return component && descriptor &&
           std::find(component->properties.begin(), component->properties.end(), descriptor->key) !=
               component->properties.end();
}

bool FrozenCatalog::SupportsContour(Kind kind) const
{
    const auto found = std::find_if(primitives_.begin(), primitives_.end(),
                                    [kind](const auto &item) { return item.kind == kind; });
    return found != primitives_.end() && found->supports_contour;
}

std::span<const PropertyDescriptor> FrozenCatalog::Properties() const
{
    return properties_;
}

std::span<const TypeDescriptor> FrozenCatalog::Types() const
{
    return types_;
}

std::span<const ModuleDescriptor> FrozenCatalog::Modules() const
{
    return modules_;
}

std::span<const PrimitiveDescriptor> FrozenCatalog::Primitives() const
{
    return primitives_;
}

CatalogLease StandardDslCatalog()
{
    static const CatalogLease catalog = [] {
        CatalogBuilder builder;
        RegisterStandardDsl(builder);
        return builder.Freeze();
    }();
    return catalog;
}

} // namespace prism::runtime
