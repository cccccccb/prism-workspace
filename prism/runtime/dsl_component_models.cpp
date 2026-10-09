#include "dsl_component_preparation_p.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {
namespace {
PropertyValue Initial(const TypedExpression &expression)
{
    if (const auto *constant = std::get_if<ConstantRef>(&expression.value)) {
        return constant->value;
    }
    if (const auto *member = std::get_if<EnumValueRef>(&expression.value)) {
        return member->value;
    }
    return std::get<PropertyValue>(expression.value);
}
} // namespace

const std::string &ExpandedComponentCompiler::ModelName(const ModelSlotRef &model) const
{
    if (model.owner != entry_->identity || model.index >= entry_->parameters.size()) {
        Fail(entry_->span, "Model identity is outside the prepared entry");
    }
    return entry_->parameters[model.index].name;
}

RuntimeValueConstraint ExpandedComponentCompiler::Constraint(const ValueTypeKey &key) const
{
    const auto &type = *catalog_->FindValueType(key);
    RuntimeValueConstraint result{type.contract, {}};
    result.members.reserve(type.members.size());
    for (const auto &member : type.members) {
        result.members.push_back(member.value);
    }
    ChargeConstraint(result);
    return result;
}

std::shared_ptr<const ComponentModelContract> ExpandedComponentCompiler::Models()
{
    auto result = std::make_shared<ComponentModelContract>();
    for (const auto &parameter : entry_->parameters) {
        Check(parameter.span);
        ModelSlotContract slot{parameter.name, {}, {Constraint(parameter.type)}};
        if (parameter.default_value) {
            slot.initial = Initial(*parameter.default_value);
        }
        result->slots.push_back(std::move(slot));
    }
    for (const auto &instance : expanded_->Instances()) {
        for (const auto &argument : instance.arguments) {
            Check(argument.span);
            const auto &declaration = *module_->Declaration(argument.parameter.owner);
            const auto &parameter = declaration.parameters.at(argument.parameter.index);
            if (const auto *model = std::get_if<ModelSlotRef>(&argument.value)) {
                ModelName(*model);
                result->slots.at(model->index).constraints.push_back(Constraint(parameter.type));
            } else if (const auto *theme = std::get_if<BoundThemeValue>(&argument.value)) {
                result->theme.push_back({theme->name, Constraint(parameter.type)});
            }
        }
    }
    PropertyObligations(expanded_->Root(), *result);
    return result;
}

void ExpandedComponentCompiler::ChargeConstraint(const RuntimeValueConstraint &constraint) const
{
    std::uint64_t bytes = sizeof(constraint);
    for (const auto &text : constraint.value.accepted_strings) {
        bytes += sizeof(std::string) + text.size();
    }
    for (const auto &member : constraint.members) {
        bytes += sizeof(PropertyValue);
        if (const auto *text = std::get_if<std::string>(&member)) {
            bytes += text->size();
        }
    }
    if (bytes > limits_.retained_bytes - constraint_bytes_) {
        Fail(entry_->span, "Resolved parameter constraint budget exceeded");
    }
    constraint_bytes_ += bytes;
}

void ExpandedComponentCompiler::PropertyObligations(const ExpandedNode &node,
                                                    ComponentModelContract &result) const
{
    for (const auto &property : node.properties) {
        Check(property.span);
        const auto *model = std::get_if<ModelSlotRef>(&property.value);
        const auto *theme = std::get_if<BoundThemeValue>(&property.value);
        if (!model && !theme) {
            continue;
        }
        const auto *descriptor = catalog_->FindProperty(property.property.property);
        RuntimeValueConstraint constraint{*descriptor, {}};
        if (descriptor->value_type) {
            constraint.members = Constraint(*descriptor->value_type).members;
        }
        for (const auto &bound : catalog_->FindType(node.type)->bounds) {
            if (bound.property == descriptor->key) {
                constraint.value.min_value = std::max(constraint.value.min_value, bound.minimum);
                constraint.value.max_value = std::min(constraint.value.max_value, bound.maximum);
            }
        }
        ChargeConstraint(constraint);
        if (model) {
            ModelName(*model);
            result.slots.at(model->index).constraints.push_back(std::move(constraint));
        } else {
            result.theme.push_back({theme->name, std::move(constraint)});
        }
    }
    for (const auto &child : node.children) {
        PropertyObligations(child, result);
    }
}

std::shared_ptr<const ComponentTrace> ExpandedComponentCompiler::Trace() const
{
    auto result = std::make_shared<ComponentTrace>();
    for (const auto &source : module_->Sources()) {
        Check(entry_->span);
        result->sources.push_back({source.id, source.source->uri});
    }
    for (const auto &instance : expanded_->Instances()) {
        Check(instance.call_site);
        const auto &declaration = *module_->Declaration(instance.declaration);
        result->instances.push_back(
            {instance.id.value,
             instance.parent ? std::optional{instance.parent->value} : std::nullopt, instance.role,
             instance.declaration.module.value, declaration.name, instance.call_site,
             instance.node_path});
    }
    return result;
}
} // namespace prism::runtime
