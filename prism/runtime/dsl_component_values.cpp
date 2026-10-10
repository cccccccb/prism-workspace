#include "dsl_component_expansion_p.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {
ComponentExpander::Value ComponentExpander::Evaluate(const TypedExpression &expression,
                                                     const Frame &frame)
{
    Check(*frame, expression.span, 0);
    if (++expressions_ > limits_.expressions) {
        Fail(*frame, expression.span, "Expanded expression budget exceeded",
             ModuleErrorCode::Budget);
    }
    const auto &value = expression.value;
    if (const auto *parameter = std::get_if<ParameterRef>(&value)) {
        if (parameter->owner != frame->declaration || !frame->arguments ||
            parameter->index >= frame->arguments->size()) {
            Fail(*frame, expression.span, "Parameter is outside its lexical instance");
        }
        return frame->arguments->at(parameter->index);
    }
    if (const auto *list = std::get_if<TypedNodeListLease>(&value)) {
        if (!*list || (*list)->owner != frame->declaration) {
            Fail(*frame, expression.span, "Node list is outside its lexical instance");
        }
        return Content{*list, frame};
    }
    if (std::holds_alternative<EmptyNodes>(value)) {
        return Content{};
    }
    if (const auto *model = std::get_if<ModelSlotRef>(&value)) {
        if (model->owner != result_.entry_ ||
            model->index >= Declaration(model->owner).parameters.size()) {
            Fail(*frame, expression.span, "Model is outside the entry document");
        }
        return Scalar{expression.type, *model, expression.span};
    }
    if (const auto *theme = std::get_if<BoundThemeValue>(&value)) {
        return Scalar{expression.type, *theme, expression.span};
    }
    if (const auto *resource = std::get_if<BoundResourceValue>(&value)) {
        return Scalar{expression.type, *resource, expression.span};
    }
    const PropertyValue *literal = std::get_if<PropertyValue>(&value);
    if (const auto *constant = std::get_if<ConstantRef>(&value)) {
        literal = &constant->value;
    } else if (const auto *enumeration = std::get_if<EnumValueRef>(&value)) {
        literal = &enumeration->value;
    }
    if (!literal) {
        Fail(*frame, expression.span, "Unresolved expansion value");
    }
    if (const auto *text = std::get_if<std::string>(literal)) {
        CountText(*frame, expression.span, *text);
    }
    return Scalar{expression.type, *literal, expression.span};
}

void ComponentExpander::ValidateParameter(const Value &value, const TypedParameter &parameter,
                                          const Frame &frame)
{
    const auto *type = result_.module_->Catalog()->FindValueType(parameter.type);
    if (type->role == ValueTypeRole::Nodes) {
        if (!std::holds_alternative<Content>(value)) {
            Fail(*frame, parameter.span, "Nodes parameter received a scalar");
        }
        return;
    }
    const auto *scalar = std::get_if<Scalar>(&value);
    if (!scalar || (!type->members.empty() && scalar->type != parameter.type)) {
        Fail(*frame, parameter.span, "Expanded parameter type/enum identity differs");
    }

    if (const auto *resource = std::get_if<BoundResourceValue>(&scalar->value)) {
        if (!type->contract.resource ||
            !(type->contract.sources & SourceBit(ValueSource::Literal)) ||
            !MatchesResource(resource->value, *type->contract.resource)) {
            Fail(*frame, scalar->span, "Expanded resource violates parameter kind/media/budget");
        }
    } else if (const auto *literal = std::get_if<PropertyValue>(&scalar->value)) {
        if (!(type->contract.sources & SourceBit(ValueSource::Literal)) ||
            !ValidPropertyValue(type->contract, *literal)) {
            Fail(*frame, scalar->span, "Expanded value violates parameter contract");
        }
    } else if (const auto *model = std::get_if<ModelSlotRef>(&scalar->value)) {
        if (!(type->contract.sources & SourceBit(ValueSource::Model))) {
            Fail(*frame, scalar->span, "Model source is forbidden on component parameter");
        }
        const auto &model_parameter = Declaration(model->owner).parameters.at(model->index);
        const auto *model_type = result_.module_->Catalog()->FindValueType(model_parameter.type);
        if (model_type->contract.stored_type != type->contract.stored_type) {
            Fail(*frame, scalar->span, "Expanded model storage differs from parameter");
        }
        if (model_parameter.default_value) {
            const auto initial = ScalarValue(*model_parameter.default_value, frame);
            if (!ValidPropertyValue(type->contract, std::get<PropertyValue>(initial.value))) {
                Fail(*frame, scalar->span, "Model default violates expanded parameter contract");
            }
        }
    } else if (!(type->contract.sources & SourceBit(ValueSource::Theme))) {
        Fail(*frame, scalar->span, "Theme source is forbidden on component parameter");
    }
}

ComponentExpander::Scalar ComponentExpander::ScalarValue(const TypedExpression &expression,
                                                         const Frame &frame)
{
    auto value = Evaluate(expression, frame);
    if (auto *scalar = std::get_if<Scalar>(&value)) {
        return std::move(*scalar);
    }
    Fail(*frame, expression.span, "Compile-time Nodes cannot supply a scalar property");
}

ExpandedProperty ComponentExpander::Property(const TypedProperty &input, const Frame &frame,
                                             bool state)
{
    const auto catalog = result_.module_->Catalog();
    const auto &declaration = Declaration(frame->declaration);
    PropertyBinder binder(catalog, {declaration.name, {}, {}});
    auto scalar = ScalarValue(input.expression, frame);
    const auto &property = binder.Descriptor(input.property);
    const auto *owner = catalog->FindType(input.property.owner);
    if (!input.property.native_slot && (!owner || owner->lowering != TypeLowering::Slot ||
                                        owner->slot_component != input.property.key || state)) {
        Fail(*frame, input.expression.span, "Property has no current native lowering");
    }
    if (property.value_type && !catalog->FindValueType(*property.value_type)->members.empty() &&
        scalar.type != property.value_type) {
        Fail(*frame, scalar.span, "Expanded property enum identity differs");
    }

    try {
        if (state) {
            binder.CheckState(input.property, scalar.span);
        }
        if (const auto *resource = std::get_if<BoundResourceValue>(&scalar.value)) {
            if (state) {
                Fail(*frame, scalar.span,
                     "Resource state changes require an owner resource protocol");
            }
            binder.CheckResource(input.property, resource->value, scalar.span);
        } else if (const auto *literal = std::get_if<PropertyValue>(&scalar.value)) {
            binder.Literal(input.property, *literal, scalar.span);
        } else if (const auto *model = std::get_if<ModelSlotRef>(&scalar.value)) {
            if (state || !(property.sources & SourceBit(ValueSource::Model))) {
                Fail(*frame, scalar.span, "Model source is forbidden on expanded property/state");
            }
            const auto &parameter = Declaration(model->owner).parameters.at(model->index);
            const auto *model_type = catalog->FindValueType(parameter.type);
            if (model_type->contract.stored_type != property.stored_type) {
                Fail(*frame, scalar.span, "Expanded model storage differs from target property");
            }
            if (parameter.default_value) {
                const auto initial = ScalarValue(*parameter.default_value, frame);
                binder.Literal(input.property, std::get<PropertyValue>(initial.value), scalar.span);
            }
        } else {
            const auto &theme = std::get<BoundThemeValue>(scalar.value);
            if (!(property.sources & SourceBit(ValueSource::Theme)) ||
                theme.type != property.type) {
                Fail(*frame, scalar.span, "Theme source/type is forbidden on expanded property");
            }
            CountText(*frame, scalar.span, theme.name);
        }
    } catch (const LoadFailure &error) {
        Fail(*frame, scalar.span, error.Diagnostic().message);
    }
    CountBytes(*frame, scalar.span, sizeof(ExpandedProperty));
    CountText(*frame, scalar.span, input.property.key.module.value);
    if (const auto *text_value = std::get_if<PropertyValue>(&scalar.value)) {
        if (const auto *text = std::get_if<std::string>(text_value)) {
            CountText(*frame, scalar.span, *text);
        }
    } else if (const auto *model = std::get_if<ModelSlotRef>(&scalar.value)) {
        CountText(*frame, scalar.span, model->owner.module.value);
    }
    return {input.property, std::move(scalar.value), scalar.span};
}
} // namespace prism::runtime
