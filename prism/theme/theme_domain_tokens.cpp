#include "prism/contracts/gradient.hpp"
#include "theme_domain_p.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {
const BoundDomainField &ThemeField(const BoundDomain &node, DomainFieldRole role)
{
    return node.fields.at(role);
}

const BoundDomainField *FindThemeField(const BoundDomain &node, DomainFieldRole role)
{
    const auto it = node.fields.find(role);
    return it == node.fields.end() ? nullptr : &it->second;
}

std::string ThemeText(const BoundDomain &node, DomainFieldRole role)
{
    return std::get<std::string>(std::get<PropertyValue>(ThemeField(node, role).value));
}

std::optional<std::string> OptionalThemeText(const BoundDomain &node, DomainFieldRole role)
{
    const auto *field = FindThemeField(node, role);
    if (!field) {
        return std::nullopt;
    }
    return std::get<std::string>(std::get<PropertyValue>(field->value));
}

unsigned ThemeCode(const BoundDomain &node, DomainFieldRole role)
{
    return ThemeField(node, role).code.value();
}

std::optional<unsigned> OptionalThemeCode(const BoundDomain &node, DomainFieldRole role)
{
    const auto *field = FindThemeField(node, role);
    if (!field || !field->code) {
        return std::nullopt;
    }
    return *field->code;
}

bool ThemeIdentifier(std::string_view text)
{
    return !text.empty() && text.size() <= 64 && std::all_of(text.begin(), text.end(), [](char c) {
        return c == '_' || c == '-' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9');
    });
}

bool IsThemeTokenNode(const BoundDomain &node)
{
    return node.strategy == DomainStrategy::ThemeNumber ||
           node.strategy == DomainStrategy::ThemeColor ||
           node.strategy == DomainStrategy::ThemeString ||
           node.strategy == DomainStrategy::ThemeGradient;
}

[[noreturn]] void ThemeError(const SourceOrigin &origin, SourceSpan span, std::string message)
{
    throw DomainBindingError(origin, span, std::move(message));
}

ThemeTokenResolver::ThemeTokenResolver(CatalogLease catalog, SourceOrigin origin,
                                       ThemeTokens tokens)
    : catalog_(std::move(catalog)), origin_(std::move(origin)), tokens_(std::move(tokens))
{
}

PropertyValue ThemeTokenResolver::Value(const BoundDomainField &field, StoredValueType storage,
                                        const SourceOrigin &field_origin, std::size_t depth)
{
    if (const auto *value = std::get_if<PropertyValue>(&field.value)) {
        if ((storage == StoredValueType::Number && std::holds_alternative<double>(*value)) ||
            (storage == StoredValueType::Color &&
             std::holds_alternative<contracts::Color>(*value)) ||
            (storage == StoredValueType::String && std::holds_alternative<std::string>(*value))) {
            return *value;
        }
        ThemeError(field_origin, field.span, "Theme token has the wrong storage type");
    }
    const auto *reference = std::get_if<DomainTokenReference>(&field.value);
    if (!reference || reference->contract.stored_type != storage) {
        ThemeError(field_origin, field.span, "Invalid theme token reference");
    }
    auto value = Resolve(reference->name, field.span, depth + 1);
    if (!ValidPropertyValue(reference->contract, value)) {
        ThemeError(field_origin, field.span,
                   "Resolved theme token exceeds its field contract: " + reference->name);
    }
    if (reference->value_type) {
        const auto *type = catalog_->FindValueType(*reference->value_type);
        if (!type || !ValidPropertyValue(type->contract, value) ||
            (!type->members.empty() &&
             std::none_of(type->members.begin(), type->members.end(),
                          [&value](const auto &member) { return member.value == value; }))) {
            ThemeError(field_origin, field.span,
                       "Resolved theme token exceeds its registered type");
        }
    }
    return value;
}

PropertyValue ThemeTokenResolver::Resolve(std::string_view name, SourceSpan span, std::size_t depth)
{
    if (depth > 64) {
        ThemeError(origin_, span, "Theme token reference depth exceeded");
    }
    const auto token = tokens_.find(name);
    if (token == tokens_.end()) {
        ThemeError(origin_, span, "Unknown theme token: " + std::string(name));
    }
    if (token->second.node->strategy == DomainStrategy::ThemeGradient) {
        ThemeError(origin_, span,
                   "Gradient token cannot be used where scalar is required: " + std::string(name));
    }
    if (const auto cached = values_.find(token->first); cached != values_.end()) {
        return cached->second;
    }
    if (!visiting_.insert(token->first).second) {
        ThemeError(token->second.origin, span, "Theme token reference cycle: " + token->first);
    }

    StoredValueType storage = StoredValueType::Color;
    if (token->second.node->strategy == DomainStrategy::ThemeNumber) {
        storage = StoredValueType::Number;
    } else if (token->second.node->strategy == DomainStrategy::ThemeString) {
        storage = StoredValueType::String;
    }
    auto value = Value(ThemeField(*token->second.node, DomainFieldRole::Value), storage,
                       token->second.origin, depth);
    visiting_.erase(token->first);
    values_.emplace(token->first, value);
    return value;
}

double ThemeTokenResolver::NumberField(const BoundDomainField &field,
                                       const SourceOrigin &field_origin)
{
    return std::get<double>(Value(field, StoredValueType::Number, field_origin));
}

contracts::Color ThemeTokenResolver::ColorField(const BoundDomainField &field,
                                                const SourceOrigin &field_origin)
{
    return std::get<contracts::Color>(Value(field, StoredValueType::Color, field_origin));
}

std::string ThemeTokenResolver::StringField(const BoundDomainField &field,
                                            const SourceOrigin &field_origin)
{
    return std::get<std::string>(Value(field, StoredValueType::String, field_origin));
}

contracts::Gradient ThemeTokenResolver::ResolveGradient(const ThemeTokenEntry &entry)
{
    const auto &node = *entry.node;
    const auto spec = ThemeText(node, DomainFieldRole::Value);
    const auto parsed = contracts::ParseGradientSpec(
        spec,
        [this, span = node.span](std::string_view token_name) -> std::optional<contracts::Color> {
            const auto it = tokens_.find(token_name);
            if (it == tokens_.end() || it->second.node->strategy != DomainStrategy::ThemeColor) {
                return std::nullopt;
            }
            const auto resolved = Resolve(token_name, span);
            if (const auto *color = std::get_if<contracts::Color>(&resolved)) {
                return *color;
            }
            return std::nullopt;
        });
    if (!parsed) {
        ThemeError(entry.origin, node.span,
                   "Invalid theme gradient '" + ThemeText(node, DomainFieldRole::Name) +
                       "': " + spec);
    }
    return *parsed;
}

void ThemeTokenResolver::Append(contracts::ThemeSnapshot &out)
{
    for (const auto &[name, entry] : tokens_) {
        if (entry.node->strategy == DomainStrategy::ThemeGradient) {
            continue;
        }
        const auto value = Resolve(name, entry.node->span);
        if (entry.node->strategy == DomainStrategy::ThemeNumber) {
            out.numbers.push_back({name, std::get<double>(value)});
        } else if (entry.node->strategy == DomainStrategy::ThemeString) {
            out.strings.push_back({name, std::get<std::string>(value)});
        } else {
            out.colors.push_back({name, std::get<contracts::Color>(value)});
        }
    }
    for (const auto &[name, entry] : tokens_) {
        if (entry.node->strategy == DomainStrategy::ThemeGradient) {
            out.gradients.push_back({name, ResolveGradient(entry)});
        }
    }
}
} // namespace prism::runtime
