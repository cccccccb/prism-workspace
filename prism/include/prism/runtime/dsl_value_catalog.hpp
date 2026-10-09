#pragma once
#include "prism/runtime/dsl_identity.hpp"
#include "prism/runtime/value_contract.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace prism::runtime {
using ValueTypeId = CatalogId<struct DslValueTypeTag>;
using ValueTypeKey = SymbolKey<struct DslValueTypeKeyTag>;

enum class ValueTypeRole { Scalar, Nodes };

struct EnumMemberDescriptor {
    std::string name;
    PropertyValue value;
    std::optional<std::uint32_t> semantic_code{};
};

struct ValueTypeDescriptor {
    ValueTypeKey key;
    std::string name;
    ValueTypeRole role{ValueTypeRole::Scalar};
    ValueContract contract;
    std::vector<EnumMemberDescriptor> members;
};
} // namespace prism::runtime
