#include "dsl_typed_module_p.hpp"
#include <utility>

namespace prism::runtime {
std::optional<PropertyValue> TypedModuleBinder::Resolve(const SyntaxValue &syntax,
                                                        const ExtensionFieldDescriptor &field)
{
    const ExpectedValue expected{field.value_type, field.contract, ValueTypeRole::Scalar};
    // Metadata strings are explicit literal fields, not delayed Theme values.
    TypedExpression expression;
    if (const auto *text = std::get_if<std::string>(&syntax.data)) {
        CountExpression();
        expression = Literal(extension_owner_, *text, syntax.span, expected);
    } else {
        expression = Expression(extension_owner_, syntax, expected, true, 0);
    }
    if (const auto *value = std::get_if<PropertyValue>(&expression.value)) {
        return *value;
    }
    if (const auto *value = std::get_if<ConstantRef>(&expression.value)) {
        return value->value;
    }
    if (const auto *value = std::get_if<EnumValueRef>(&expression.value)) {
        return value->value;
    }
    return std::nullopt;
}

void TypedModuleBinder::BindExtension(const DeclarationRef &owner, TypedNode &node, TypeId type,
                                      const SyntaxModifier &modifier, ExtensionBinder &binder)
{
    Check(0);
    CountExpression();
    extension_owner_ = owner;
    const auto key = graph_->ResolveExtension(owner.source, {modifier.name, modifier.name_span});
    const auto extension = binder.Bind(type, key, modifier, *this);
    TypedExtension result;
    result.key = key;
    result.span = modifier.span;

    if (const auto *state = std::get_if<BoundStateExtension>(&extension.value)) {
        TypedNode payload;
        PropertyWriteSet written;
        std::vector<PropertyRef> references;
        for (const auto &input : state->properties) {
            BindProperty(owner, payload, input.property, input.argument->value, written);
            const auto &value = payload.properties.back().expression.value;
            if (std::holds_alternative<ModelSlotRef>(value)) {
                Fail(owner, input.argument->value.span,
                     "state values require constants, parameters or theme references; live models "
                     "are unsupported");
            }
            references.push_back(input.property);
        }
        binder.ClaimState(state->condition, references, modifier.span);
        result.value = TypedStateExtension{state->condition, std::move(payload.properties)};
    } else if (const auto *transition = std::get_if<BoundTransitionExtension>(&extension.value)) {
        binder.ClaimTransition(transition->property, modifier.span);
        CountText(transition->spec.motion);
        result.value = *transition;
    } else {
        binder.ClaimGesture(modifier.span);
        const auto &gesture = std::get<GestureSpec>(extension.value);
        CountText(gesture.action);
        result.value = gesture;
    }

    node.extensions.push_back(std::move(result));
}
} // namespace prism::runtime
