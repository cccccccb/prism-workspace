#pragma once
#include "prism/runtime/dsl_typed_module.hpp"

namespace prism::runtime {
// Local deterministic preorder identities, scoped to this immutable expansion.
struct ComponentInstanceId {
    std::size_t value{};
    bool operator==(const ComponentInstanceId &) const = default;
};

struct ExpandedNodeId {
    std::size_t value{};
    bool operator==(const ExpandedNodeId &) const = default;
};

using ExpandedValue =
    std::variant<PropertyValue, ModelSlotRef, BoundThemeValue, BoundResourceValue>;

struct ExpandedArgument {
    ParameterRef parameter;
    ExpandedValue value;
    SourceSpan span;
};

struct ComponentInstance {
    ComponentInstanceId id;
    std::optional<ComponentInstanceId> parent;
    ComponentInstanceRole role;
    DeclarationRef declaration;
    SourceSpan call_site;
    std::vector<std::size_t> node_path;
    // Scalar parameter obligations survive expansion, including unused live bindings.
    std::vector<ExpandedArgument> arguments;
};

struct ExpandedProperty {
    PropertyRef property;
    ExpandedValue value;
    SourceSpan span;
};

struct ExpandedStateExtension {
    StateCondition condition;
    std::vector<ExpandedProperty> properties;
};

struct ExpandedExtension {
    ExtensionKey key;
    std::variant<ExpandedStateExtension, BoundTransitionExtension, GestureSpec> value;
    SourceSpan span;
};

struct ExpandedNode {
    ExpandedNodeId id;
    ComponentInstanceId instance;
    TypeKey type;
    SourceSpan span;
    std::vector<ExpandedProperty> properties;
    std::vector<ExpandedExtension> extensions;
    std::optional<BoundGeometry> geometry;
    std::vector<ExpandedNode> children;
};

struct ComponentExpansionLimits {
    std::size_t nodes{8192};
    std::size_t instances{8192};
    std::size_t steps{65536};
    std::size_t expressions{65536};
    std::size_t depth{64};
    std::size_t literal_bytes{8 * 1024 * 1024};
    std::size_t output_bytes{8 * 1024 * 1024};
};

class ComponentExpander;

class ExpandedComponent {
public:
    TypedModuleLease Module() const;
    DeclarationRef Entry() const;
    const ExpandedNode &Root() const;
    std::span<const ComponentInstance> Instances() const;
    std::size_t NodeCount() const;

private:
    TypedModuleLease module_;
    DeclarationRef entry_;
    ExpandedNode root_;
    std::vector<ComponentInstance> instances_;
    std::size_t node_count_{};
    friend class ComponentExpander;
};

using ExpandedComponentLease = std::shared_ptr<const ExpandedComponent>;
// Pure preparation; no IO, live Scene/state, model updates, images or GPU ownership.
ExpandedComponentLease ExpandComponent(TypedModuleLease, const DeclarationRef &entry,
                                       std::stop_token stop = {},
                                       ComponentExpansionLimits limits = {});
} // namespace prism::runtime
