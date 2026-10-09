#include "theme_domain_p.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {
const BoundDomainField &ThemeField(const BoundDomain &node, DomainFieldRole role)
{
    return node.fields.at(role);
}

std::string ThemeText(const BoundDomain &node, DomainFieldRole role)
{
    return std::get<std::string>(std::get<PropertyValue>(ThemeField(node, role).value));
}

unsigned ThemeCode(const BoundDomain &node, DomainFieldRole role)
{
    return ThemeField(node, role).code.value();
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

contracts::Color ThemeTokenResolver::Color(const BoundDomain &node, DomainFieldRole role)
{
    return std::get<contracts::Color>(Value(ThemeField(node, role), StoredValueType::Color));
}

void ThemeTokenResolver::Append(contracts::ThemeSnapshot &out)
{
    for (const auto &[name, token] : tokens_) {
        const auto value = Resolve(name, token->span);
        if (token->strategy == DomainStrategy::ThemeNumber) {
            out.numbers.push_back({name, std::get<double>(value)});
        } else {
            out.colors.push_back({name, std::get<contracts::Color>(value)});
        }
    }
}
} // namespace prism::runtime
