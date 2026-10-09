#pragma once
#include "prism/runtime/dsl_module.hpp"
#include "prism/runtime/dsl_module_lock.hpp"
#include "prism/runtime/extension_binder.hpp"
#include "prism/runtime/geometry_binder.hpp"
#include "prism/runtime/loading_domain_handler.hpp"
#include "prism/runtime/motion_domain_handler.hpp"
#include "prism/runtime/property_binder.hpp"
#include "prism/runtime/theme_domain_handler.hpp"
#include <compare>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

namespace prism::runtime {
// IDs are local to the owning immutable IR and catalog, never persistent identities.
struct DeclarationRef {
    ModuleId module;
    SourceId source;
    DeclarationId declaration;

    auto operator<=>(const DeclarationRef &other) const
    {
        return std::tie(module, source.value, declaration) <=>
               std::tie(other.module, other.source.value, other.declaration);
    }

    bool operator==(const DeclarationRef &) const = default;
};

struct ParameterRef {
    DeclarationRef owner;
    std::size_t index{};
};

struct ModelSlotRef {
    DeclarationRef owner;
    std::size_t index{};
};

struct ConstantRef {
    DeclarationRef declaration;
    PropertyValue value;
};

struct EnumValueRef {
    ValueTypeKey type;
    std::size_t member{};
    PropertyValue value;
};

struct EmptyNodes {};

using BoundResourceValue = ImportedResource;
struct TypedNodeList;
using TypedNodeListLease = std::shared_ptr<const TypedNodeList>;

struct TypedExpression {
    std::optional<ValueTypeKey> type;
    std::variant<PropertyValue, ParameterRef, ModelSlotRef, ConstantRef, EnumValueRef,
                 BoundThemeValue, EmptyNodes, TypedNodeListLease, BoundResourceValue>
        value;
    SourceSpan span;
};

struct TypedParameter {
    std::string name;
    ValueTypeKey type;
    std::optional<TypedExpression> default_value;
    SourceSpan span;
};

struct TypedProperty {
    PropertyRef property;
    TypedExpression expression;
};

struct TypedArgument {
    ParameterRef parameter;
    TypedExpression expression;
};

struct TypedStateExtension {
    StateCondition condition;
    // Nearest-target/Visual ancestry is checked after component expansion (D5).
    std::vector<TypedProperty> properties;
};

struct TypedExtension {
    ExtensionKey key;
    std::variant<TypedStateExtension, BoundTransitionExtension, GestureSpec> value;
    SourceSpan span;
};

struct TypedNode {
    std::variant<TypeKey, DeclarationRef> target;
    std::vector<TypedProperty> properties;
    std::vector<TypedArgument> arguments;
    std::vector<TypedNode> children;
    std::vector<TypedExtension> extensions;
    std::optional<BoundGeometry> geometry;
    SourceSpan span;
    std::optional<TypedExpression> content;
};

struct TypedNodeList {
    DeclarationRef owner;
    std::vector<TypedNode> nodes;
};

struct TypedDeclaration {
    DeclarationRef identity;
    std::string name;
    ModuleSymbolKind kind;
    std::vector<TypedParameter> parameters; // Document parameters are Host model slots.
    std::optional<TypedExpression> constant;
    std::optional<TypedNode> root;
    BoundDomainLease domain;
    std::optional<LoadDefinition> loading;
    std::optional<ThemeDefinition> theme;
    std::optional<MotionDefinition> motion;
    SourceSpan span;
};

struct TypedEntry {
    std::string role;
    DeclarationRef declaration;
};

struct TypedSource {
    ModuleId module;
    SourceId id;
    SourceLease source;
};

struct ModuleBindingLimits {
    std::size_t declarations{4096};
    std::size_t nodes{32768};
    std::size_t expressions{65536};
    std::size_t depth{64};
    std::size_t literal_bytes{8 * 1024 * 1024};
};
class TypedModuleBinder;

class TypedModuleIR {
public:
    CatalogLease Catalog() const;
    ContentDigest CatalogDigest() const;
    const ModuleBuildContext &Context() const;
    std::span<const TypedDeclaration> Declarations() const;
    const TypedDeclaration *Declaration(const DeclarationRef &) const;
    std::span<const TypedEntry> Entries() const;
    std::span<const TypedSource> Sources() const;
    const ModuleContentLock &ContentLock() const;

private:
    CatalogLease catalog_;
    ContentDigest catalog_digest_;
    ModuleBuildContext context_;
    std::vector<TypedSource> sources_;
    std::vector<TypedDeclaration> declarations_;
    std::map<DeclarationRef, std::size_t> declaration_indices_;
    std::vector<TypedEntry> entries_;
    ModuleContentLock lock_;
    friend class TypedModuleBinder;
};

using TypedModuleLease = std::shared_ptr<const TypedModuleIR>;
TypedModuleLease BindModule(ResolvedModuleLease graph, std::stop_token stop = {},
                            ModuleBindingLimits limits = {});
} // namespace prism::runtime
