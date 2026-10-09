#pragma once
#include "prism/compiler/source.hpp"
#include "prism/runtime/value_contract.hpp"
#include <memory>

namespace prism::runtime {
enum class ComponentInstanceRole { Document, Component, Projection };

// Resolved runtime contracts contain values and identities, never AST/module IR.
struct RuntimeValueConstraint {
    ValueContract value;
    std::vector<PropertyValue> members;
    bool Accepts(const PropertyValue &) const;
};

struct ModelSlotContract {
    std::string name;
    std::optional<PropertyValue> initial;
    std::vector<RuntimeValueConstraint> constraints;
};

struct ThemeValueConstraint {
    std::string name;
    RuntimeValueConstraint constraint;
};

struct ComponentModelContract {
    std::vector<ModelSlotContract> slots;
    std::vector<ThemeValueConstraint> theme;
    std::uint64_t RetainedBytes() const noexcept;
};

struct ComponentInstanceTrace {
    std::size_t id{};
    std::optional<std::size_t> parent;
    ComponentInstanceRole role;
    std::string module;
    std::string declaration;
    compiler::SourceSpan call_site;
    std::vector<std::size_t> node_path;
};

struct ComponentTrace {
    std::vector<compiler::SourceOrigin> sources;
    std::vector<ComponentInstanceTrace> instances;
    std::uint64_t RetainedBytes() const noexcept;
};

struct ComponentNodeOrigin {
    compiler::SourceSpan span;
    std::size_t instance{};
    std::size_t expanded_node{};
    bool generated{};
    bool operator==(const ComponentNodeOrigin &) const = default;
};
} // namespace prism::runtime
