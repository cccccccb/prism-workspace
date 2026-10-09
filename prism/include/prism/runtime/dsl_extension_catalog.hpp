#pragma once

#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/dsl_identity.hpp"
#include "prism/runtime/dsl_value_catalog.hpp"
#include <optional>
#include <string>
#include <vector>

namespace prism::runtime {
using ExtensionId = CatalogId<struct DslExtensionTag>;
using ExtensionKey = SymbolKey<struct DslExtensionKeyTag>;

// These identify implemented lowering strategies, never author spellings or versions.
enum class ExtensionStrategy { State, Transition, Gesture };
enum class ExtensionFieldRole {
    Condition,
    Scope,
    Property,
    Duration,
    Easing,
    Motion,
    Action,
    Threshold
};

struct ExtensionFieldDescriptor {
    std::string name;
    ExtensionFieldRole role;
    ValueContract contract;
    std::optional<ValueTypeKey> value_type;
    bool required{};
    bool integer{};
};

struct ExtensionDescriptor {
    ExtensionKey key;
    std::string name;
    ExtensionStrategy strategy;
    std::vector<Kind> kinds;
    std::vector<ExtensionFieldDescriptor> fields;
};
} // namespace prism::runtime
