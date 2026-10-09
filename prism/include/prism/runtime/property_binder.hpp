#pragma once
#include "prism/runtime/dsl_syntax.hpp"
#include "prism/runtime/prepared_component.hpp"
#include <map>
#include <set>

namespace prism::runtime {
struct PropertyRef {
    TypeId owner;
    PropertyId property;
    PropertyKey key;
    std::optional<DslProperty> native_slot;
};

struct BoundModelValue {
    std::string name;
    StoredValueType type;
};

struct BoundThemeValue {
    std::string name;
    DslValueType type;
};

using BoundPropertyValue = std::variant<PropertyValue, BoundModelValue, BoundThemeValue>;

struct BoundProperty {
    PropertyRef property;
    BoundPropertyValue value;
    SourceSpan span;
};

// Duplicate detection uses semantic/canonical slots, never author spelling.
class PropertyWriteSet {
public:
    bool Insert(const PropertyRef &property);
    bool Contains(const PropertyRef &property) const;

private:
    std::set<PropertyKey> keys_;
    std::set<DslProperty> slots_;
};

class PropertyBinder {
public:
    void CheckResource(const PropertyRef &, const ResourceLease &, SourceSpan = {},
                       int line = 1) const;
    PropertyBinder(CatalogLease catalog, ComponentSource source);
    PropertyRef Resolve(TypeId owner, std::string_view name, SourceSpan span = {},
                        int line = 1) const;
    PropertyRef Resolve(TypeId owner, const PropertyKey &key, SourceSpan span = {},
                        int line = 1) const;
    PropertyRef Positional(TypeId owner, std::size_t index, SourceSpan span = {},
                           int line = 1) const;
    BoundProperty Bind(const PropertyRef &property, const SyntaxValue &value, int line = 1);
    BoundProperty Literal(const PropertyRef &property, PropertyValue value, SourceSpan span = {},
                          int line = 1) const;
    std::optional<PropertyValue> ModifierDefault(const PropertyRef &property) const;
    void CheckRequired(TypeId owner, const PropertyWriteSet &written, SourceSpan span = {},
                       int line = 1) const;
    void CheckState(const PropertyRef &property, SourceSpan span = {}, int line = 1) const;
    void CheckTransition(const PropertyRef &property, SourceSpan span = {}, int line = 1) const;
    const PropertyDescriptor &Descriptor(const PropertyRef &property) const;
    [[noreturn]] void Error(SourceSpan span, int line, std::string message) const;

private:
    CatalogLease catalog_;
    ComponentSource source_;
    std::map<std::string, StoredValueType, std::less<>> models_;
    void ValidateLiteral(const PropertyRef &property, const PropertyValue &value, SourceSpan span,
                         int line) const;
};
} // namespace prism::runtime
