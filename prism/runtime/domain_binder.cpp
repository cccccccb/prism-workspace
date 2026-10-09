#include "prism/runtime/domain_binder.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {
void DomainValueResolver::EnterDomain(const SyntaxNode &, std::size_t)
{
}

void DomainValueResolver::DomainReference(const SyntaxValue &, std::string_view)
{
}

LiteralDomainValues::LiteralDomainValues(CatalogLease catalog) : catalog_(std::move(catalog))
{
}

DomainKey LiteralDomainValues::DomainDeclaration(const SyntaxNode &node)
{
    const auto *descriptor = catalog_->FindDomain(node.name);
    return descriptor ? descriptor->key : DomainKey{};
}

std::optional<PropertyValue> LiteralDomainValues::DomainValue(const SyntaxValue &value,
                                                              const DomainFieldDescriptor &)
{
    if (const auto *number = std::get_if<double>(&value.data)) {
        return *number;
    }
    if (const auto *text = std::get_if<std::string>(&value.data)) {
        return *text;
    }
    if (const auto *boolean = std::get_if<bool>(&value.data)) {
        return *boolean;
    }
    if (const auto *color = std::get_if<ColorValue>(&value.data)) {
        const auto rgba = color->rgba;
        return contracts::Color{
            static_cast<std::uint8_t>(rgba >> 24), static_cast<std::uint8_t>(rgba >> 16),
            static_cast<std::uint8_t>(rgba >> 8), static_cast<std::uint8_t>(rgba)};
    }
    return std::nullopt;
}

DomainBinder::DomainBinder(CatalogLease catalog, SourceOrigin origin, DomainBindingLimits limits)
    : catalog_(std::move(catalog)), origin_(std::move(origin)), limits_(limits)
{
    if (!catalog_) {
        Error({}, "Missing domain catalog");
    }
}

[[noreturn]] void DomainBinder::Error(SourceSpan span, std::string message) const
{
    throw DomainBindingError(origin_, span, std::move(message));
}

BoundDomainField DomainBinder::Scalar(const DomainFieldDescriptor &field, const SyntaxValue &syntax,
                                      DomainValueResolver &resolver)
{
    if (++values_ > limits_.values) {
        Error(syntax.span, "Domain value budget exceeded");
    }
    const auto *reference = std::get_if<std::string>(&syntax.data);
    if ((field.contract.sources & SourceBit(ValueSource::Theme)) && reference &&
        reference->starts_with('@')) {
        const auto name = reference->substr(1);
        const bool identifier =
            !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(), [](char c) {
                return c == '_' || c == '-' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9');
            });
        if (!identifier || name.size() > limits_.literal_bytes - literal_bytes_) {
            Error(syntax.span, "Invalid domain token reference or literal byte budget exceeded");
        }
        literal_bytes_ += name.size();
        resolver.DomainReference(syntax, name);
        return {DomainTokenReference{name, field.contract, field.value_type}, {}, syntax.span};
    }

    const auto value = resolver.DomainValue(syntax, field);
    if (!value || !ValidPropertyValue(field.contract, *value)) {
        Error(syntax.span, "Domain field does not satisfy its value contract: " + field.name);
    }
    if (const auto *text = std::get_if<std::string>(&*value)) {
        if (text->size() > limits_.literal_bytes - literal_bytes_) {
            Error(syntax.span, "Domain literal byte budget exceeded");
        }
        literal_bytes_ += text->size();
    }
    BoundDomainField result{*value, {}, syntax.span};
    if (!field.value_type) {
        return result;
    }
    const auto *type = catalog_->FindValueType(*field.value_type);
    if (!ValidPropertyValue(type->contract, *value)) {
        Error(syntax.span, "Domain field exceeds its registered value type: " + field.name);
    }
    if (!type->members.empty()) {
        const auto member =
            std::find_if(type->members.begin(), type->members.end(),
                         [&value](const auto &item) { return item.value == *value; });
        if (member == type->members.end()) {
            Error(syntax.span, "Domain field requires a registered enum: " + field.name);
        }
        result.code = member->semantic_code;
    }
    return result;
}

void DomainBinder::Field(BoundDomain &out, const DomainDescriptor &descriptor, DomainFieldRole role,
                         const Arguments &arguments, DomainValueResolver &resolver)
{
    if (out.fields.contains(role)) {
        return;
    }
    const auto found = std::find_if(descriptor.fields.begin(), descriptor.fields.end(),
                                    [role](const auto &item) { return item.role == role; });
    auto field = *found;
    const auto argument = arguments.find(role);
    if (argument == arguments.end()) {
        if (field.required) {
            Error(out.span, "Missing domain field: " + field.name);
        }
        if (field.contract.default_value) {
            out.fields.emplace(role, BoundDomainField{*field.contract.default_value, {}, out.span});
        }
        return;
    }

    if (field.selector) {
        Field(out, descriptor, *field.selector, arguments, resolver);
        const auto code = out.fields.at(*field.selector).code;
        const auto selected =
            std::find_if(field.cases.begin(), field.cases.end(),
                         [code](const auto &item) { return code && item.selector_code == *code; });
        if (selected == field.cases.end()) {
            Error(argument->second->span, "Missing domain field type case");
        }
        field.contract = selected->contract;
        field.value_type = selected->value_type;
    }
    const auto &syntax = argument->second->value;
    if (!field.list) {
        out.fields.emplace(role, Scalar(field, syntax, resolver));
        return;
    }
    const auto *list = std::get_if<SyntaxValue::List>(&syntax.data);
    if (!list || list->size() > field.max_items) {
        Error(syntax.span, "Domain field requires a bounded list: " + field.name);
    }
    std::vector<PropertyValue> values;
    for (const auto &item : *list) {
        values.push_back(std::get<PropertyValue>(Scalar(field, item, resolver).value));
    }
    out.fields.emplace(role, BoundDomainField{std::move(values), {}, syntax.span});
}

BoundDomain DomainBinder::Node(const SyntaxNode &syntax, DomainValueResolver &resolver,
                               std::size_t depth, const DomainDescriptor *parent)
{
    if (depth > limits_.depth || ++nodes_ > limits_.nodes) {
        Error(syntax.span, "Domain node/depth budget exceeded");
    }
    resolver.EnterDomain(syntax, depth);
    const auto *descriptor = catalog_->FindDomain(resolver.DomainDeclaration(syntax));
    if (!descriptor) {
        Error(syntax.name_span, "Unknown registered domain declaration: " + syntax.name);
    }
    if ((!parent && !descriptor->root) ||
        (parent && std::find(parent->children.begin(), parent->children.end(),
                             descriptor->strategy) == parent->children.end())) {
        Error(syntax.span, "Domain declaration is not allowed in this context");
    }
    if (!syntax.modifiers.empty()) {
        Error(syntax.modifiers.front().span, "Domain declarations do not accept modifiers");
    }
    if (syntax.children.size() > descriptor->max_children) {
        Error(syntax.span, "Domain child budget exceeded");
    }
    Arguments arguments;
    std::size_t position = 0;
    for (const auto &argument : syntax.arguments) {
        if (argument.name.empty()) {
            if (position >= descriptor->positional.size() ||
                !arguments.emplace(descriptor->positional[position++], &argument).second) {
                Error(argument.span, "Unknown or duplicate positional domain field");
            }
            continue;
        }
        const auto field =
            std::find_if(descriptor->fields.begin(), descriptor->fields.end(),
                         [&argument](const auto &item) { return item.name == argument.name; });
        if (field == descriptor->fields.end()) {
            Error(argument.span, "Unknown domain field: " + argument.name);
        }
        if (!arguments.emplace(field->role, &argument).second) {
            Error(argument.span, "Duplicate domain field: " + argument.name);
        }
    }

    BoundDomain out{descriptor->key, descriptor->strategy, {}, {}, syntax.span};
    for (const auto &field : descriptor->fields) {
        Field(out, *descriptor, field.role, arguments, resolver);
    }
    for (const auto &child : syntax.children) {
        out.children.push_back(Node(child, resolver, depth + 1, descriptor));
    }
    return out;
}

BoundDomainLease DomainBinder::Bind(const SyntaxNode &syntax, DomainValueResolver &resolver)
{
    nodes_ = values_ = literal_bytes_ = 0;
    return std::make_shared<const BoundDomain>(Node(syntax, resolver, 0, nullptr));
}
} // namespace prism::runtime
