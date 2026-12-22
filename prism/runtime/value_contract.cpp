#include "prism/runtime/value_contract.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace prism::runtime {
namespace {
bool MatchingStorage(const ValueContract &contract)
{
    switch (contract.type) {
    case DslValueType::Number:
        return contract.stored_type == StoredValueType::Number;
    case DslValueType::Color:
        return contract.stored_type == StoredValueType::Color;
    case DslValueType::Boolean:
        return contract.stored_type == StoredValueType::Boolean;
    case DslValueType::String:
        return contract.stored_type == StoredValueType::String ||
               contract.stored_type == StoredValueType::Resource;
    case DslValueType::Text:
        return contract.stored_type == StoredValueType::String;
    }
    return false;
}
} // namespace

bool ValidPropertyValue(const ValueContract &property, const PropertyValue &value)
{
    switch (property.stored_type) {
    case StoredValueType::Number: {
        const auto *number = std::get_if<double>(&value);
        return number && std::isfinite(*number) && *number >= property.min_value &&
               *number <= property.max_value && (property.allow_zero || *number != 0);
    }
    case StoredValueType::Color:
        return std::holds_alternative<contracts::Color>(value);
    case StoredValueType::Boolean:
        return std::holds_alternative<bool>(value);
    case StoredValueType::Resource:
        return std::holds_alternative<contracts::ResourceId>(value) &&
               static_cast<bool>(std::get<contracts::ResourceId>(value));
    case StoredValueType::String: {
        const auto *text = std::get_if<std::string>(&value);
        if (!text || text->size() > property.string_limit ||
            (!property.allow_empty && text->empty())) {
            return false;
        }
        if (property.string_limit != std::string::npos && text->find('\0') != std::string::npos) {
            return false;
        }
        return property.accepted_strings.empty() ||
               std::find(property.accepted_strings.begin(), property.accepted_strings.end(),
                         *text) != property.accepted_strings.end();
    }
    }
    return false;
}

bool ValidValueContract(const ValueContract &contract)
{
    if ((contract.stored_type == StoredValueType::Resource &&
         (!contract.resource || !ValidResourceContract(*contract.resource))) ||
        (contract.stored_type != StoredValueType::Resource && contract.resource)) {
        return false;
    }
    if (!MatchingStorage(contract) || !std::isfinite(contract.min_value) ||
        !std::isfinite(contract.max_value) || contract.min_value > contract.max_value ||
        !contract.sources || (contract.sources & ~7U) ||
        ((contract.sources & SourceBit(ValueSource::Theme)) &&
         contract.type != DslValueType::Number && contract.type != DslValueType::Color &&
         !(contract.type == DslValueType::String &&
           contract.stored_type == StoredValueType::String))) {
        return false;
    }
    if (contract.stored_type != StoredValueType::String &&
        (!contract.accepted_strings.empty() || contract.string_limit != std::string::npos ||
         !contract.allow_empty)) {
        return false;
    }
    std::set<std::string> seen;
    for (const auto &value : contract.accepted_strings) {
        if (value.find('\0') != std::string::npos || !seen.insert(value).second ||
            !ValidPropertyValue(contract, value)) {
            return false;
        }
    }
    return !contract.default_value || ((contract.sources & SourceBit(ValueSource::Literal)) &&
                                       ValidPropertyValue(contract, *contract.default_value));
}
} // namespace prism::runtime
