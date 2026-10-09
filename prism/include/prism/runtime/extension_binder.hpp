#pragma once

#include "prism/runtime/property_binder.hpp"
#include <optional>
#include <span>
#include <variant>

namespace prism::runtime {
// Synchronous compiler services. Nothing here is stored in a Scene or render packet.
class ExtensionValueResolver {
public:
    virtual ~ExtensionValueResolver() = default;
    virtual std::optional<PropertyValue> Resolve(const SyntaxValue &,
                                                 const ExtensionFieldDescriptor &) = 0;
};

class LiteralExtensionValues final : public ExtensionValueResolver {
public:
    std::optional<PropertyValue> Resolve(const SyntaxValue &,
                                         const ExtensionFieldDescriptor &) override;
};

struct StatePropertyInput {
    PropertyRef property;
    const SyntaxArgument *argument; // Borrowed for this compiler call only; never published.
};

struct BoundStateExtension {
    StateCondition condition;
    std::vector<StatePropertyInput> properties;
};

struct BoundTransitionExtension {
    PropertyRef property;
    TransitionSpec spec;
};

struct BoundExtension {
    ExtensionKey key;
    std::variant<BoundStateExtension, BoundTransitionExtension, GestureSpec> value;
};

class ExtensionBinder {
public:
    ExtensionBinder(CatalogLease, ComponentSource);
    BoundExtension Bind(TypeId owner, const ExtensionKey &, const SyntaxModifier &,
                        ExtensionValueResolver &) const;
    void ClaimState(StateCondition, std::span<const PropertyRef>, SourceSpan span);
    void ClaimTransition(const PropertyRef &, SourceSpan span);
    void ClaimGesture(SourceSpan span);

private:
    struct FieldValue {
        PropertyValue value;
        SourceSpan span;
        std::optional<unsigned> code;
    };

    using Fields = std::map<ExtensionFieldRole, FieldValue>;
    CatalogLease catalog_;
    PropertyBinder properties_;
    std::vector<std::pair<StateCondition, PropertyRef>> state_writes_;
    PropertyWriteSet transition_writes_;
    bool gesture_written_{};
    Fields BindFields(const ExtensionDescriptor &, const SyntaxModifier &, ExtensionValueResolver &,
                      std::vector<const SyntaxArgument *> &) const;
    FieldValue Field(const ExtensionFieldDescriptor &, PropertyValue, SourceSpan) const;
    BoundStateExtension State(TypeId, const Fields &, std::span<const SyntaxArgument *const>,
                              SourceSpan) const;
    BoundTransitionExtension Transition(TypeId, const Fields &, SourceSpan) const;
    GestureSpec Gesture(const Fields &, SourceSpan) const;
};
} // namespace prism::runtime
