#include "prism/runtime/extension_binder.hpp"
#include "prism/contracts/motion.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace prism::runtime {
namespace {
std::string FieldError(ExtensionFieldRole role)
{
    switch (role) {
    case ExtensionFieldRole::Condition:
        return "unknown state condition";
    case ExtensionFieldRole::Scope:
        return "state scope must be the literal target";
    case ExtensionFieldRole::Property:
        return "property cannot transition";
    case ExtensionFieldRole::Duration:
        return "transition durationMs must be an integer from 0 to 10000";
    case ExtensionFieldRole::Easing:
        return "unknown transition easing";
    case ExtensionFieldRole::Motion:
        return "invalid motion reference";
    case ExtensionFieldRole::Action:
        return "gesture action requires a literal string in [1, 128] bytes";
    case ExtensionFieldRole::Threshold:
        return "gesture threshold requires a numeric literal in [0, 1024]";
    }
    return "invalid extension field";
}
} // namespace

std::optional<PropertyValue> LiteralExtensionValues::Resolve(const SyntaxValue &value,
                                                             const ExtensionFieldDescriptor &)
{
    if (const auto *number = std::get_if<double>(&value.data)) {
        return *number;
    }
    if (const auto *text = std::get_if<std::string>(&value.data)) {
        return *text;
    }
    if (const auto *boolean = std::get_if<bool>(&value.data)) {
        return *boolean;
    }
    if (const auto *color = std::get_if<ColorValue>(&value.data)) {
        const auto rgba = color->rgba;
        return contracts::Color{
            static_cast<std::uint8_t>(rgba >> 24), static_cast<std::uint8_t>(rgba >> 16),
            static_cast<std::uint8_t>(rgba >> 8), static_cast<std::uint8_t>(rgba)};
    }
    return std::nullopt;
}

ExtensionBinder::ExtensionBinder(CatalogLease catalog, ComponentSource source)
    : catalog_(catalog), properties_(std::move(catalog), std::move(source))
{
}

ExtensionBinder::FieldValue ExtensionBinder::Field(const ExtensionFieldDescriptor &field,
                                                   PropertyValue value, SourceSpan span) const
{
    if (!ValidPropertyValue(field.contract, value) ||
        (field.integer && (!std::holds_alternative<double>(value) ||
                           std::trunc(std::get<double>(value)) != std::get<double>(value)))) {
        properties_.Error(span, static_cast<int>(span.begin.line), FieldError(field.role));
    }
    FieldValue result{std::move(value), span, {}};
    if (field.value_type) {
        const auto *type = catalog_->FindValueType(*field.value_type);
        if (!ValidPropertyValue(type->contract, result.value)) {
            properties_.Error(span, static_cast<int>(span.begin.line), FieldError(field.role));
        }
        if (!type->members.empty()) {
            const auto member =
                std::find_if(type->members.begin(), type->members.end(),
                             [&result](const auto &item) { return item.value == result.value; });
            if (member == type->members.end()) {
                properties_.Error(span, static_cast<int>(span.begin.line), FieldError(field.role));
            }
            result.code = member->semantic_code;
        }
    }
    return result;
}

ExtensionBinder::Fields
ExtensionBinder::BindFields(const ExtensionDescriptor &descriptor, const SyntaxModifier &modifier,
                            ExtensionValueResolver &resolver,
                            std::vector<const SyntaxArgument *> &payload) const
{
    Fields fields;
    for (const auto &argument : modifier.arguments) {
        const auto found =
            std::find_if(descriptor.fields.begin(), descriptor.fields.end(),
                         [&argument](const auto &field) { return field.name == argument.name; });
        if (found == descriptor.fields.end()) {
            if (descriptor.strategy == ExtensionStrategy::State && !argument.name.empty()) {
                payload.push_back(&argument);
                continue;
            }
            properties_.Error(argument.span, argument.line,
                              "unknown " + descriptor.name + " argument: " + argument.name);
        }
        if (fields.contains(found->role)) {
            properties_.Error(argument.span, argument.line,
                              "duplicate " + descriptor.name + " argument: " + argument.name);
        }
        const auto value = resolver.Resolve(argument.value, *found);
        if (!value) {
            properties_.Error(argument.value.span, argument.line, FieldError(found->role));
        }
        fields.emplace(found->role, Field(*found, *value, argument.value.span));
    }
    for (const auto &field : descriptor.fields) {
        if (fields.contains(field.role)) {
            continue;
        }
        if (field.required) {
            properties_.Error(modifier.span, modifier.line,
                              descriptor.strategy == ExtensionStrategy::State
                                  ? "state requires when, scope and at least one property"
                                  : "missing " + descriptor.name + " argument: " + field.name);
        }
        if (field.contract.default_value) {
            fields.emplace(field.role, Field(field, *field.contract.default_value, modifier.span));
        }
    }
    return fields;
}

BoundStateExtension ExtensionBinder::State(TypeId owner, const Fields &fields,
                                           std::span<const SyntaxArgument *const> payload,
                                           SourceSpan span) const
{
    BoundStateExtension result{
        static_cast<StateCondition>(*fields.at(ExtensionFieldRole::Condition).code), {}};
    PropertyWriteSet written;
    for (const auto *argument : payload) {
        const auto ref = properties_.Resolve(owner, argument->name, argument->span, argument->line);
        properties_.CheckState(ref, argument->span, argument->line);
        if (!ref.native_slot) {
            properties_.Error(argument->span, argument->line,
                              "state property has no runtime lowering");
        }
        if (!written.Insert(ref)) {
            properties_.Error(argument->span, argument->line, "duplicate state property");
        }
        result.properties.push_back({ref, argument});
    }
    if (result.properties.empty()) {
        properties_.Error(span, static_cast<int>(span.begin.line),
                          "state requires at least one property");
    }
    return result;
}

BoundTransitionExtension ExtensionBinder::Transition(TypeId owner, const Fields &fields,
                                                     SourceSpan span) const
{
    using Role = ExtensionFieldRole;
    const bool motion = fields.contains(Role::Motion);
    if (motion ? (fields.contains(Role::Duration) || fields.contains(Role::Easing))
               : (!fields.contains(Role::Duration) || !fields.contains(Role::Easing))) {
        properties_.Error(span, static_cast<int>(span.begin.line),
                          "transition requires property and either motion or durationMs/easing");
    }
    const auto &target = fields.at(Role::Property);
    const auto &name = std::get<std::string>(target.value);
    if (!catalog_->FindProperty(owner, name)) {
        properties_.Error(target.span, static_cast<int>(target.span.begin.line),
                          "property cannot transition: " + name);
    }
    const auto ref =
        properties_.Resolve(owner, name, target.span, static_cast<int>(target.span.begin.line));
    properties_.CheckTransition(ref, target.span, static_cast<int>(target.span.begin.line));
    if (!ref.native_slot) {
        properties_.Error(target.span, static_cast<int>(target.span.begin.line),
                          "transition property has no runtime lowering");
    }

    BoundTransitionExtension result{ref, {*ref.native_slot, 0, animation::Easing::Linear, {}}};
    if (motion) {
        result.spec.motion = std::get<std::string>(fields.at(Role::Motion).value);
        if (!contracts::ValidMotionName(result.spec.motion)) {
            properties_.Error(fields.at(Role::Motion).span, static_cast<int>(span.begin.line),
                              "invalid motion reference");
        }
    } else {
        result.spec.duration_ms =
            static_cast<std::uint32_t>(std::get<double>(fields.at(Role::Duration).value));
        result.spec.easing = static_cast<animation::Easing>(*fields.at(Role::Easing).code);
    }
    return result;
}

GestureSpec ExtensionBinder::Gesture(const Fields &fields, SourceSpan span) const
{
    GestureSpec result{std::get<std::string>(fields.at(ExtensionFieldRole::Action).value),
                       std::get<double>(fields.at(ExtensionFieldRole::Threshold).value)};
    if (!ValidGestureSpec(result)) {
        properties_.Error(span, static_cast<int>(span.begin.line),
                          "gesture requires an action and threshold in [0, 1024]");
    }
    return result;
}

BoundExtension ExtensionBinder::Bind(TypeId owner, const ExtensionKey &key,
                                     const SyntaxModifier &modifier,
                                     ExtensionValueResolver &resolver) const
{
    const auto *descriptor = catalog_->FindExtension(key);
    const auto *type = catalog_->FindType(owner);
    if (!descriptor || !type) {
        properties_.Error(modifier.span, modifier.line, "unknown extension/type identity");
    }
    if (std::find(descriptor->kinds.begin(), descriptor->kinds.end(), type->kind) ==
        descriptor->kinds.end()) {
        properties_.Error(modifier.span, modifier.line,
                          descriptor->strategy == ExtensionStrategy::Gesture
                              ? "gesture requires one InteractionTarget declaration"
                          : descriptor->strategy == ExtensionStrategy::Transition
                              ? "property cannot transition on " + type->name
                              : "state property not supported on " + type->name);
    }

    std::vector<const SyntaxArgument *> payload;
    const auto fields = BindFields(*descriptor, modifier, resolver, payload);
    switch (descriptor->strategy) {
    case ExtensionStrategy::State:
        return {key, State(owner, fields, payload, modifier.span)};
    case ExtensionStrategy::Transition:
        return {key, Transition(owner, fields, modifier.span)};
    case ExtensionStrategy::Gesture:
        return {key, Gesture(fields, modifier.span)};
    }
    properties_.Error(modifier.span, modifier.line, "unsupported extension strategy");
}

void ExtensionBinder::ClaimState(StateCondition condition, std::span<const PropertyRef> properties,
                                 SourceSpan span)
{
    for (const auto &ref : properties) {
        for (const auto &[previous, property] : state_writes_) {
            if (ref.key != property.key &&
                (!ref.native_slot || ref.native_slot != property.native_slot)) {
                continue;
            }
            if (condition == previous) {
                properties_.Error(span, static_cast<int>(span.begin.line),
                                  "duplicate state condition property");
            }
            if (IsFocusCondition(condition) || IsFocusCondition(previous)) {
                properties_.Error(span, static_cast<int>(span.begin.line),
                                  "focus state property conflicts with another condition");
            }
        }
    }
    for (const auto &ref : properties) {
        state_writes_.emplace_back(condition, ref);
    }
}

void ExtensionBinder::ClaimTransition(const PropertyRef &ref, SourceSpan span)
{
    if (!transition_writes_.Insert(ref)) {
        properties_.Error(span, static_cast<int>(span.begin.line), "duplicate transition property");
    }
}

void ExtensionBinder::ClaimGesture(SourceSpan span)
{
    if (gesture_written_) {
        properties_.Error(span, static_cast<int>(span.begin.line),
                          "gesture requires one InteractionTarget declaration");
    }
    gesture_written_ = true;
}
} // namespace prism::runtime
