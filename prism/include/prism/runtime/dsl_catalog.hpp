#pragma once

#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/dsl_domain_catalog.hpp"
#include "prism/runtime/dsl_extension_catalog.hpp"
#include "prism/runtime/dsl_geometry_catalog.hpp"
#include "prism/runtime/dsl_identity.hpp"
#include "prism/runtime/dsl_value_catalog.hpp"
#include "prism/runtime/value_contract.hpp"
#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace prism::runtime {

struct ModuleDescriptor {
    ModuleId id;
    std::vector<ModuleId> dependencies;
};

struct PrimitiveDescriptor {
    Kind kind;
    bool supports_contour{};
};

struct PropertyDescriptor : ValueContract {
    PropertyKey key;
    std::string name;
    Dirty affects{Dirty::None};
    std::optional<DslProperty> target;
    std::vector<Kind> transition_kinds;
    std::vector<Kind> state_kinds;
    std::optional<PropertyValue> modifier_default;
    std::optional<ValueTypeKey> value_type;
};

struct PropertyBounds {
    PropertyKey property;
    double minimum{};
    double maximum{16384};
};

enum class TypeLowering { Native, Content, Slot };

struct TypeDescriptor {
    TypeKey key;
    std::string name;
    Kind kind{Kind::Box};
    std::optional<TypeKey> base;
    std::vector<TypeKey> dependencies;
    std::vector<PropertyKey> properties;
    std::vector<PropertyKey> positional;
    bool allows_children{};
    std::optional<TypeKey> label_type;
    double default_spacing{};
    // Derived native execution mask; never used to identify public properties.
    std::uint64_t allowed_properties{};
    std::vector<PropertyKey> required_properties;
    std::vector<PropertyBounds> bounds;
    TypeLowering lowering{TypeLowering::Native};
    // Content is a registered compile-time projection, not a Scene primitive.
    std::optional<ValueTypeKey> content_type;
    // Registered static mount identity, consumed by layout lowering, never a Scene property.
    std::optional<PropertyKey> slot_component;
};

enum class CatalogErrorCode { Duplicate, MissingReference, Cycle, InvalidDescriptor };

class CatalogError : public std::runtime_error {
public:
    CatalogError(CatalogErrorCode code, std::string message);
    CatalogErrorCode Code() const noexcept;

private:
    CatalogErrorCode code_;
};

class CatalogBuilder;

class FrozenCatalog {
public:
    FrozenCatalog(const FrozenCatalog &) = delete;
    FrozenCatalog &operator=(const FrozenCatalog &) = delete;

    const PropertyDescriptor *FindProperty(PropertyId id) const;
    const PropertyDescriptor *FindProperty(const PropertyKey &key) const;
    const PropertyDescriptor *FindProperty(std::string_view name) const;
    const PropertyDescriptor *FindProperty(DslProperty target) const;
    const PropertyDescriptor *FindProperty(TypeId type, std::string_view name) const;
    const PropertyDescriptor *FindProperty(const ModuleId &module, std::string_view name) const;
    const TypeDescriptor *FindType(TypeId id) const;
    const TypeDescriptor *FindType(const TypeKey &key) const;
    const TypeDescriptor *FindType(std::string_view name) const;
    const TypeDescriptor *FindType(const ModuleId &module, std::string_view name) const;
    PropertyId Identity(const PropertyKey &key) const;
    TypeId Identity(const TypeKey &key) const;
    bool Allows(TypeId type, PropertyId property) const;
    bool SupportsContour(Kind kind) const;
    std::span<const PropertyDescriptor> Properties() const;
    std::span<const TypeDescriptor> Types() const;
    std::span<const ModuleDescriptor> Modules() const;
    std::span<const PrimitiveDescriptor> Primitives() const;
    const ValueTypeDescriptor *FindValueType(ValueTypeId) const;
    const ValueTypeDescriptor *FindValueType(const ValueTypeKey &) const;
    const ValueTypeDescriptor *FindValueType(const ModuleId &, std::string_view) const;
    ValueTypeId Identity(const ValueTypeKey &) const;
    std::span<const ValueTypeDescriptor> ValueTypes() const;
    const ExtensionDescriptor *FindExtension(ExtensionId) const;
    const ExtensionDescriptor *FindExtension(const ExtensionKey &) const;
    const ExtensionDescriptor *FindExtension(std::string_view) const;
    ExtensionId Identity(const ExtensionKey &) const;
    std::span<const ExtensionDescriptor> Extensions() const;
    const GeometryDescriptor *FindGeometry(GeometryId) const;
    const GeometryDescriptor *FindGeometry(const GeometryKey &) const;
    const GeometryDescriptor *FindGeometry(std::string_view) const;
    GeometryId Identity(const GeometryKey &) const;
    std::span<const GeometryDescriptor> Geometries() const;
    const DomainDescriptor *FindDomain(DomainId) const;
    const DomainDescriptor *FindDomain(const DomainKey &) const;
    const DomainDescriptor *FindDomain(std::string_view) const;
    DomainId Identity(const DomainKey &) const;
    std::span<const DomainDescriptor> Domains() const;

private:
    FrozenCatalog() = default;
    std::vector<ModuleDescriptor> modules_;
    std::vector<PrimitiveDescriptor> primitives_;
    std::vector<PropertyDescriptor> properties_;
    std::vector<TypeDescriptor> types_;
    std::vector<ValueTypeDescriptor> value_types_;
    std::vector<ExtensionDescriptor> extensions_;
    std::vector<GeometryDescriptor> geometries_;
    std::vector<DomainDescriptor> domains_;
    std::map<DomainKey, DomainId> domain_ids_;
    std::map<std::string, DomainId, std::less<>> unique_domains_;
    std::map<GeometryKey, GeometryId> geometry_ids_;
    std::map<std::string, GeometryId, std::less<>> unique_geometries_;
    std::map<ExtensionKey, ExtensionId> extension_ids_;
    std::map<std::string, ExtensionId, std::less<>> unique_extensions_;
    std::map<ValueTypeKey, ValueTypeId> value_type_ids_;
    std::map<std::pair<ModuleId, std::string>, ValueTypeId> value_type_names_;
    std::map<PropertyKey, PropertyId> property_ids_;
    std::map<TypeKey, TypeId> type_ids_;
    std::map<std::pair<ModuleId, std::string>, PropertyId> property_names_;
    std::map<std::pair<ModuleId, std::string>, TypeId> type_names_;
    std::map<std::string, PropertyId, std::less<>> unique_properties_;
    std::map<std::string, TypeId, std::less<>> unique_types_;
    std::map<DslProperty, PropertyId> native_properties_;

    // Logical memoization only: descriptors remain immutable. The module layer
    // computes the canonical fingerprint once; failed attempts remain retryable.
    mutable std::once_flag content_digest_once_;
    mutable std::array<unsigned char, 32> content_digest_{};

    friend class CatalogBuilder;
    friend class CatalogDigestAccess;
};

using CatalogLease = std::shared_ptr<const FrozenCatalog>;

class CatalogBuilder {
public:
    void AddModule(ModuleDescriptor module);
    void AddPrimitive(PrimitiveDescriptor primitive);
    void AddProperty(PropertyDescriptor property);
    void AddType(TypeDescriptor type);
    void AddValueType(ValueTypeDescriptor type);
    void AddExtension(ExtensionDescriptor extension);
    void AddGeometry(GeometryDescriptor);
    void AddDomain(DomainDescriptor);
    CatalogLease Freeze() const;

private:
    std::vector<ModuleDescriptor> modules_;
    std::vector<PrimitiveDescriptor> primitives_;
    std::vector<PropertyDescriptor> properties_;
    std::vector<TypeDescriptor> types_;
    std::vector<ValueTypeDescriptor> value_types_;
    std::vector<ExtensionDescriptor> extensions_;
    std::vector<GeometryDescriptor> geometries_;
    std::vector<DomainDescriptor> domains_;
    void FreezeValueTypes(FrozenCatalog &) const;
    void FreezeExtensions(FrozenCatalog &) const;
    void FreezeGeometries(FrozenCatalog &) const;
    void FreezeDomains(FrozenCatalog &) const;
};

// Trusted current SDK contributions. No dynamic code, Scene or GPU initialization.
void RegisterStandardDsl(CatalogBuilder &builder);
CatalogLease StandardDslCatalog();
PropertyKey NativePropertyKey(DslProperty property);

} // namespace prism::runtime
