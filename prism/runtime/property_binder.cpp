#include "prism/runtime/property_binder.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
void PropertyBinder::CheckResource(const PropertyRef &property, const ResourceLease &resource,
                                   SourceSpan span, int line) const
{
    const auto &descriptor = Descriptor(property);
    if (!(descriptor.sources & SourceBit(ValueSource::Literal)) || !descriptor.resource ||
        !MatchesResource(resource, *descriptor.resource)) {
        Error(span, line, "Resource violates registered property kind/media/budget");
    }
}

bool PropertyWriteSet::Insert(const PropertyRef &property)
{
    if (Contains(property)) {
        return false;
    }
    keys_.insert(property.key);
    if (property.native_slot) {
        slots_.insert(*property.native_slot);
    }
    return true;
}

bool PropertyWriteSet::Contains(const PropertyRef &property) const
{
    return keys_.contains(property.key) ||
           (property.native_slot && slots_.contains(*property.native_slot));
}

PropertyBinder::PropertyBinder(CatalogLease catalog, ComponentSource source)
    : catalog_(std::move(catalog)), source_(std::move(source))
{
    if (!catalog_) {
        throw std::invalid_argument("PropertyBinder requires a frozen catalog");
    }
}

void PropertyBinder::Error(SourceSpan span, int line, std::string message) const
{
    const auto location = span.source.value ? std::optional<SourceSpan>{span} : std::nullopt;
    throw LoadFailure({LoadStage::Semantic, source_, line, std::move(message), location});
}

PropertyRef PropertyBinder::Resolve(TypeId owner, std::string_view name, SourceSpan span,
                                    int line) const
{
    const auto *type = catalog_->FindType(owner);
    const auto *property = catalog_->FindProperty(owner, name);
    if (!type || !property) {
        Error(span, line,
              (type && catalog_->FindProperty(name) ? "property not allowed on " + type->name + ": "
                                                    : "unknown property: ") +
                  std::string(name));
    }
    return {owner, catalog_->Identity(property->key), property->key, property->target};
}

PropertyRef PropertyBinder::Resolve(TypeId owner, const PropertyKey &key, SourceSpan span,
                                    int line) const
{
    const auto id = catalog_->Identity(key);
    if (!catalog_->Allows(owner, id)) {
        Error(span, line, "Property key is not allowed by its owner");
    }
    const auto *property = catalog_->FindProperty(id);
    return {owner, id, key, property->target};
}

PropertyRef PropertyBinder::Positional(TypeId owner, std::size_t index, SourceSpan span,
                                       int line) const
{
    const auto *type = catalog_->FindType(owner);
    if (!type || index >= type->positional.size()) {
        Error(span, line,
              !type || type->positional.empty()
                  ? "component has no positional argument"
                  : "too many positional arguments for " + type->name);
    }
    return Resolve(owner, type->positional[index], span, line);
}

const PropertyDescriptor &PropertyBinder::Descriptor(const PropertyRef &property) const
{
    const auto *descriptor = catalog_->FindProperty(property.property);
    if (!descriptor || descriptor->key != property.key ||
        descriptor->target != property.native_slot ||
        !catalog_->Allows(property.owner, property.property)) {
        throw std::invalid_argument("PropertyRef does not belong to this binder catalog/type");
    }
    return *descriptor;
}

void PropertyBinder::ValidateLiteral(const PropertyRef &property, const PropertyValue &value,
                                     SourceSpan span, int line) const
{
    const auto &descriptor = Descriptor(property);
    bool matching = false;
    switch (descriptor.stored_type) {
    case StoredValueType::Number:
        matching = std::holds_alternative<double>(value);
        break;
    case StoredValueType::Boolean:
        matching = std::holds_alternative<bool>(value);
        break;
    case StoredValueType::Color:
        matching = std::holds_alternative<contracts::Color>(value);
        break;
    case StoredValueType::String:
    case StoredValueType::Resource:
        matching = std::holds_alternative<std::string>(value);
        break;
    }
    if (!matching) {
        Error(span, line, "wrong value type for '" + descriptor.name + "'");
    }
    bool valid = ValidPropertyValue(descriptor, value);
    if (descriptor.stored_type == StoredValueType::Resource) {
        const auto *uri = std::get_if<std::string>(&value);
        valid = uri && !uri->empty() && uri->find('\0') == std::string::npos;
    }
    const auto *type = catalog_->FindType(property.owner);
    for (const auto &bound : type->bounds) {
        if (bound.property == property.key) {
            const auto *number = std::get_if<double>(&value);
            valid = valid && number && *number >= bound.minimum && *number <= bound.maximum;
        }
    }
    if (!valid) {
        Error(span, line,
              (descriptor.stored_type == StoredValueType::Number ? "invalid numeric value for '"
                                                                 : "invalid string value for '") +
                  descriptor.name + "'");
    }
}

BoundProperty PropertyBinder::Literal(const PropertyRef &property, PropertyValue value,
                                      SourceSpan span, int line) const
{
    const auto &descriptor = Descriptor(property);
    if (!(descriptor.sources & SourceBit(ValueSource::Literal))) {
        Error(span, line, "literal source is not supported for '" + descriptor.name + "'");
    }
    ValidateLiteral(property, value, span, line);
    return {property, std::move(value), span};
}

BoundProperty PropertyBinder::Bind(const PropertyRef &property, const SyntaxValue &value, int line)
{
    const auto &descriptor = Descriptor(property);
    if (const auto *binding = std::get_if<BindingValue>(&value.data)) {
        if (!(descriptor.sources & SourceBit(ValueSource::Model)) || binding->name.empty()) {
            Error(value.span, line,
                  "binding source is not supported for '" + descriptor.name + "'");
        }
        const auto [it, inserted] = models_.emplace(binding->name, descriptor.stored_type);
        if (!inserted && it->second != descriptor.stored_type) {
            Error(value.span, line, "inconsistent model binding type: " + binding->name);
        }
        return {property, BoundModelValue{binding->name, descriptor.stored_type}, value.span};
    }
    if (const auto *text = std::get_if<std::string>(&value.data); text && text->starts_with('@')) {
        if (!(descriptor.sources & SourceBit(ValueSource::Theme)) || text->size() == 1) {
            Error(value.span, line, "theme references require a numeric or color property");
        }
        return {property, BoundThemeValue{text->substr(1), descriptor.type}, value.span};
    }
    if (const auto *number = std::get_if<double>(&value.data)) {
        return Literal(property, *number, value.span, line);
    }
    if (const auto *boolean = std::get_if<bool>(&value.data)) {
        return Literal(property, *boolean, value.span, line);
    }
    if (const auto *text = std::get_if<std::string>(&value.data)) {
        return Literal(property, *text, value.span, line);
    }
    if (const auto *color = std::get_if<ColorValue>(&value.data)) {
        const auto rgba = color->rgba;
        return Literal(property,
                       contracts::Color{static_cast<std::uint8_t>(rgba >> 24),
                                        static_cast<std::uint8_t>(rgba >> 16),
                                        static_cast<std::uint8_t>(rgba >> 8),
                                        static_cast<std::uint8_t>(rgba)},
                       value.span, line);
    }
    Error(value.span, line, "unbound expression for property '" + descriptor.name + "'");
}

std::optional<PropertyValue> PropertyBinder::ModifierDefault(const PropertyRef &property) const
{
    return Descriptor(property).modifier_default;
}

void PropertyBinder::CheckRequired(TypeId owner, const PropertyWriteSet &written, SourceSpan span,
                                   int line) const
{
    const auto *type = catalog_->FindType(owner);
    if (!type) {
        Error(span, line, "Invalid required property owner");
    }
    for (const auto &key : type->required_properties) {
        const auto ref = Resolve(owner, key, span, line);
        if (!written.Contains(ref) && !Descriptor(ref).default_value) {
            Error(span, line, type->name + " requires " + Descriptor(ref).name);
        }
    }
}

void PropertyBinder::CheckState(const PropertyRef &property, SourceSpan span, int line) const
{
    const auto &descriptor = Descriptor(property);
    const auto kind = catalog_->FindType(property.owner)->kind;
    if (std::find(descriptor.state_kinds.begin(), descriptor.state_kinds.end(), kind) ==
        descriptor.state_kinds.end()) {
        Error(span, line, "state property not supported on component: " + descriptor.name);
    }
}

void PropertyBinder::CheckTransition(const PropertyRef &property, SourceSpan span, int line) const
{
    const auto &descriptor = Descriptor(property);
    const auto kind = catalog_->FindType(property.owner)->kind;
    if (std::find(descriptor.transition_kinds.begin(), descriptor.transition_kinds.end(), kind) ==
        descriptor.transition_kinds.end()) {
        Error(span, line, "property cannot transition on component: " + descriptor.name);
    }
}
} // namespace prism::runtime
