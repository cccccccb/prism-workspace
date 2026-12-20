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
                                        std::size_t depth)
{
    if (const auto *value = std::get_if<PropertyValue>(&field.value)) {
        if ((storage == StoredValueType::Number && std::holds_alternative<double>(*value)) ||
            (storage == StoredValueType::Color &&
             std::holds_alternative<contracts::Color>(*value))) {
            return *value;
        }
        ThemeError(origin_, field.span, "Theme token has the wrong storage type");
    }
    const auto *reference = std::get_if<DomainTokenReference>(&field.value);
    if (!reference || reference->contract.stored_type != storage) {
        ThemeError(origin_, field.span, "Invalid theme token reference");
    }
    auto value = Resolve(reference->name, field.span, depth + 1);
    if (!ValidPropertyValue(reference->contract, value)) {
        ThemeError(origin_, field.span,
                   "Resolved theme token exceeds its field contract: " + reference->name);
    }
    if (reference->value_type) {
        const auto *type = catalog_->FindValueType(*reference->value_type);
        if (!type || !ValidPropertyValue(type->contract, value) ||
            (!type->members.empty() &&
             std::none_of(type->members.begin(), type->members.end(),
                          [&value](const auto &member) { return member.value == value; }))) {
            ThemeError(origin_, field.span, "Resolved theme token exceeds its registered type");
        }
    }
    return value;
}

PropertyValue ThemeTokenResolver::Resolve(std::string_view name, SourceSpan span, std::size_t depth)
{
    if (depth > 64) {
        ThemeError(origin_, span, "Theme token reference depth exceeded");
    }
    const auto token = tokens_.find(std::string(name));
    if (token == tokens_.end()) {
        ThemeError(origin_, span, "Unknown theme token: " + std::string(name));
    }
    if (token->second->strategy == DomainStrategy::ThemeGradient) {
        ThemeError(origin_, span,
                   "Gradient token cannot be used where scalar is required: " + std::string(name));
    }
    if (const auto cached = values_.find(token->first); cached != values_.end()) {
        return cached->second;
    }
    if (!visiting_.insert(token->first).second) {
        ThemeError(origin_, span, "Theme token reference cycle: " + token->first);
    }

    const auto storage = token->second->strategy == DomainStrategy::ThemeNumber
                             ? StoredValueType::Number
                             : StoredValueType::Color;
    auto value = Value(ThemeField(*token->second, DomainFieldRole::Value), storage, depth);
    visiting_.erase(token->first);
    values_.emplace(token->first, value);
    return value;
}

double ThemeTokenResolver::Number(const BoundDomain &node, DomainFieldRole role)
{
    return std::get<double>(Value(ThemeField(node, role), StoredValueType::Number));
}

double ThemeTokenResolver::OptionalNumber(const BoundDomain &node, DomainFieldRole role,
                                          double fallback)
{
    const auto *field = FindThemeField(node, role);
    if (!field) {
        return fallback;
    }
    return std::get<double>(Value(*field, StoredValueType::Number));
}

contracts::Color ThemeTokenResolver::Color(const BoundDomain &node, DomainFieldRole role)
{
    return std::get<contracts::Color>(Value(ThemeField(node, role), StoredValueType::Color));
}

contracts::Color ThemeTokenResolver::OptionalColor(const BoundDomain &node, DomainFieldRole role,
                                                   contracts::Color fallback)
{
    const auto *field = FindThemeField(node, role);
    if (!field) {
        return fallback;
    }
    return std::get<contracts::Color>(Value(*field, StoredValueType::Color));
}

contracts::Gradient ThemeTokenResolver::ResolveGradient(const BoundDomain &node)
{
    const auto spec = ThemeText(node, DomainFieldRole::Value);
    const auto parsed = contracts::ParseGradientSpec(
        spec,
        [this, span = node.span](std::string_view token_name) -> std::optional<contracts::Color> {
            const auto it = tokens_.find(std::string(token_name));
            if (it == tokens_.end() || it->second->strategy != DomainStrategy::ThemeColor) {
                return std::nullopt;
            }
            const auto resolved = Resolve(token_name, span);
            if (const auto *color = std::get_if<contracts::Color>(&resolved)) {
                return *color;
            }
            return std::nullopt;
        });
    if (!parsed) {
        ThemeError(origin_, node.span,
                   "Invalid theme gradient '" + ThemeText(node, DomainFieldRole::Name) +
                       "': " + spec);
    }
    return *parsed;
}

void ThemeTokenResolver::Append(contracts::ThemeSnapshot &out)
{
    for (const auto &[name, token] : tokens_) {
        if (token->strategy == DomainStrategy::ThemeGradient) {
            continue;
        }
        const auto value = Resolve(name, token->span);
        if (token->strategy == DomainStrategy::ThemeNumber) {
            out.numbers.push_back({name, std::get<double>(value)});
        } else {
            out.colors.push_back({name, std::get<contracts::Color>(value)});
        }
    }
    for (const auto &[name, token] : tokens_) {
        if (token->strategy == DomainStrategy::ThemeGradient) {
            out.gradients.push_back({name, ResolveGradient(*token)});
        }
    }
}
} // namespace prism::runtime
