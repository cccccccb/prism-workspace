#pragma once
#include "prism/runtime/dsl_value_type.hpp"
#include "prism/runtime/property.hpp"
#include "prism/runtime/resource_contract.hpp"
#include <optional>
#include <vector>

namespace prism::runtime {
enum class ValueSource : unsigned { Literal = 1, Model = 2, Theme = 4 };

constexpr unsigned SourceBit(ValueSource source)
{
    return static_cast<unsigned>(source);
}

// Shared scalar/storage contract. No AST, component factory or live resource ownership.
struct ValueContract {
    DslValueType type{DslValueType::Number};
    StoredValueType stored_type{StoredValueType::Number};
    double min_value{0};
    double max_value{16384};
    bool allow_zero{true};
    std::vector<std::string> accepted_strings;
    std::size_t string_limit{std::string::npos};
    bool allow_empty{true};
    unsigned sources{SourceBit(ValueSource::Literal) | SourceBit(ValueSource::Model)};
    std::optional<PropertyValue> default_value;
    std::optional<ResourceContract> resource{};
};

bool ValidValueContract(const ValueContract &contract);
bool ValidPropertyValue(const ValueContract &contract, const PropertyValue &value);
} // namespace prism::runtime
