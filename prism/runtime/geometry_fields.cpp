#include "prism/runtime/extension_binder.hpp"
#include "prism/runtime/geometry_binder.hpp"
#include <algorithm>
#include <string>
#include <utility>

namespace prism::runtime {
namespace {
bool ThemeName(std::string_view name)
{
    if (name.empty() || name.size() > 64) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || c == '-';
    });
}

std::string FieldError(const GeometryFieldDescriptor &field, const FrozenCatalog &catalog)
{
    if (field.contract.stored_type == StoredValueType::Number) {
        const auto range =
            field.contract.min_value < 0
                ? "within +/-" + std::to_string(static_cast<unsigned>(field.contract.max_value))
                : "within 0.." + std::to_string(static_cast<unsigned>(field.contract.max_value));
        return "Contour " + field.name + " requires a finite numeric literal " + range +
               ((field.contract.sources & SourceBit(ValueSource::Theme)) ? " or @theme number"
                                                                         : "");
    }
    std::string values;
    if (field.value_type) {
        for (const auto &member : catalog.FindValueType(*field.value_type)->members) {
            if (!values.empty()) {
                values += " or ";
            }
            values += std::get<std::string>(member.value);
        }
    }
    return "Contour recipe " + field.name + " requires the literal " + values +
           (field.role == GeometryFieldRole::Space ? "; normalized is unsupported" : "");
}
} // namespace

std::optional<GeometryKey> GeometryValueResolver::Recipe(const SyntaxValue &)
{
    return std::nullopt;
}

void GeometryValueResolver::Enter(const SyntaxNode &, std::size_t)
{
}

LiteralGeometryValues::LiteralGeometryValues(CatalogLease catalog) : catalog_(std::move(catalog))
{
}

GeometryKey LiteralGeometryValues::Declaration(const SyntaxNode &node)
{
    const auto *descriptor = catalog_->FindGeometry(node.name);
    return descriptor ? descriptor->key : GeometryKey{};
}

std::optional<GeometryValue> LiteralGeometryValues::Value(const SyntaxValue &value,
                                                          const GeometryFieldDescriptor &field)
{
    if (const auto *text = std::get_if<std::string>(&value.data);
        text && text->starts_with('@') &&
        (field.contract.sources & SourceBit(ValueSource::Theme))) {
        return BoundThemeValue{text->substr(1), field.contract.type};
    }
    LiteralExtensionValues literal;
    const auto resolved = literal.Resolve(value, {});
    return resolved ? std::optional<GeometryValue>{*resolved} : std::nullopt;
}

GeometryBinder::GeometryBinder(CatalogLease catalog, ComponentSource source)
    : catalog_(catalog), errors_(std::move(catalog), std::move(source))
{
}

const GeometryDescriptor &GeometryBinder::Descriptor(const SyntaxNode &node,
                                                     GeometryValueResolver &resolver) const
{
    const auto *descriptor = catalog_->FindGeometry(resolver.Declaration(node));
    if (!descriptor) {
        errors_.Error(node.name_span, node.line, "unsupported Contour command: " + node.name);
    }
    return *descriptor;
}

GeometryBinder::FieldValue GeometryBinder::Field(const GeometryFieldDescriptor &field,
                                                 GeometryValue value, SourceSpan span) const
{
    const int line = static_cast<int>(span.begin.line);
    if (const auto *theme = std::get_if<BoundThemeValue>(&value)) {
        if (!(field.contract.sources & SourceBit(ValueSource::Theme)) ||
            theme->type != field.contract.type || !ThemeName(theme->name)) {
            errors_.Error(span, line,
                          "Contour recipe " + field.name +
                              " requires a valid @theme number name of at most 64 bytes");
        }
        return {std::move(value), {}};
    }
    const auto &literal = std::get<PropertyValue>(value);
    if (!(field.contract.sources & SourceBit(ValueSource::Literal)) ||
        !ValidPropertyValue(field.contract, literal)) {
        errors_.Error(span, line, FieldError(field, *catalog_));
    }
    FieldValue result{std::move(value), {}};
    if (field.value_type) {
        const auto *type = catalog_->FindValueType(*field.value_type);
        const auto &stored = std::get<PropertyValue>(result.value);
        if (!ValidPropertyValue(type->contract, stored)) {
            errors_.Error(span, line, FieldError(field, *catalog_));
        }
        if (!type->members.empty()) {
            const auto found =
                std::find_if(type->members.begin(), type->members.end(),
                             [&stored](const auto &item) { return item.value == stored; });
            if (found == type->members.end()) {
                errors_.Error(span, line, FieldError(field, *catalog_));
            }
            result.code = found->semantic_code;
        }
    }
    return result;
}

GeometryBinder::Fields GeometryBinder::BindFields(const GeometryDescriptor &descriptor,
                                                  const SyntaxNode &node,
                                                  GeometryValueResolver &resolver,
                                                  std::optional<std::string_view> selector) const
{
    const bool recipe = descriptor.strategy == GeometryStrategy::AttachedPanel;
    const auto name = node.name + (recipe ? " recipe" : "");
    if (!node.modifiers.empty()) {
        errors_.Error(node.modifiers.front().span, node.modifiers.front().line,
                      name + " geometry declarations do not accept modifiers");
    }
    Fields fields;
    for (const auto &argument : node.arguments) {
        if (selector && argument.name == *selector) {
            continue;
        }
        const auto found =
            std::find_if(descriptor.fields.begin(), descriptor.fields.end(),
                         [&argument](const auto &field) { return field.name == argument.name; });
        if (argument.name.empty() || found == descriptor.fields.end()) {
            errors_.Error(argument.span, argument.line,
                          "unknown or positional " + name + " field: " + argument.name);
        }
        if (fields.contains(found->role)) {
            errors_.Error(argument.span, argument.line,
                          "duplicate " + name + " field: " + argument.name);
        }
        const auto value = resolver.Value(argument.value, *found);
        if (!value) {
            errors_.Error(argument.value.span, argument.line, FieldError(*found, *catalog_));
        }
        fields.emplace(found->role, Field(*found, *value, argument.value.span));
    }
    for (const auto &field : descriptor.fields) {
        if (fields.contains(field.role) || field.role == GeometryFieldRole::Recipe) {
            continue;
        }
        if (field.required) {
            errors_.Error(node.span, node.line,
                          "missing " + name + (recipe ? " field: " : " coordinate: ") + field.name);
        }
        if (field.contract.default_value) {
            fields.emplace(field.role, Field(field, *field.contract.default_value, node.span));
        }
    }
    return fields;
}

const GeometryDescriptor *GeometryBinder::SelectRecipe(const GeometryDescriptor &descriptor,
                                                       const SyntaxNode &node,
                                                       GeometryValueResolver &resolver) const
{
    const auto selector =
        std::find_if(descriptor.fields.begin(), descriptor.fields.end(),
                     [](const auto &field) { return field.role == GeometryFieldRole::Recipe; });
    const SyntaxArgument *selected = nullptr;
    for (const auto &argument : node.arguments) {
        if (argument.name != selector->name) {
            continue;
        }
        if (selected) {
            errors_.Error(argument.span, argument.line,
                          "duplicate " + node.name + " recipe field: " + selector->name);
        }
        selected = &argument;
    }
    if (!selected) {
        return nullptr;
    }
    const auto key = resolver.Recipe(selected->value);
    const auto *text = std::get_if<std::string>(&selected->value.data);
    std::string expected;
    for (const auto &allowed : descriptor.recipes) {
        const auto *recipe = catalog_->FindGeometry(allowed);
        if (!expected.empty()) {
            expected += " or ";
        }
        expected += recipe->name;
        if (ValidPropertyValue(selector->contract, recipe->name) &&
            ((key && *key == allowed) || (!key && text && *text == recipe->name))) {
            return recipe;
        }
    }
    errors_.Error(selected->value.span, selected->line,
                  "Contour recipe " + selector->name + " requires the literal " + expected);
}
} // namespace prism::runtime
