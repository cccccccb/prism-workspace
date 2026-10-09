#include "dsl_component_expansion_p.hpp"
#include <algorithm>
#include <utility>

namespace prism::runtime {
namespace {
bool HasProperty(const ExpandedNode &node, DslProperty slot)
{
    return std::any_of(node.properties.begin(), node.properties.end(),
                       [slot](const auto &p) { return p.property.native_slot == slot; });
}
} // namespace

void ComponentExpander::Emit(const TypedNode &node, const Frame &frame,
                             std::vector<ExpandedNode> &output,
                             const std::vector<std::size_t> &parent_path, bool root, bool visual,
                             bool target, std::size_t depth)
{
    Check(*frame, node.span, depth);
    if (++steps_ > limits_.steps) {
        Fail(*frame, node.span, "Component expansion step budget exceeded",
             ModuleErrorCode::Budget);
    }
    auto path = parent_path;
    if (!root) {
        path.push_back(output.size());
    }
    if (const auto *ref = std::get_if<DeclarationRef>(&node.target)) {
        const auto called = Invoke(node, *ref, frame, path);
        Emit(*Declaration(*ref).root, called, output, parent_path, root, visual, target, depth + 1);
        return;
    }
    const auto *type = result_.module_->Catalog()->FindType(std::get<TypeKey>(node.target));
    if (type->lowering == TypeLowering::Content) {
        auto value = Evaluate(*node.content, frame);
        const auto *content = std::get_if<Content>(&value);
        if (!content) {
            Fail(*frame, node.span, "Content projection requires a Nodes value");
        }
        if (!content->list) {
            return;
        }
        Environment projection = *content->environment;
        projection.instance = Instance(ComponentInstanceRole::Projection, projection.declaration,
                                       node.span, frame->instance, path);
        const auto projected = std::make_shared<const Environment>(std::move(projection));
        for (const auto &child : content->list->nodes) {
            Emit(child, projected, output, parent_path, root, visual, target, depth + 1);
        }
        return;
    }

    output.push_back(Native(node, *type, frame, path, root, visual, target, depth));
}

ExpandedNode ComponentExpander::Native(const TypedNode &node, const TypeDescriptor &type,
                                       const Frame &frame, const std::vector<std::size_t> &path,
                                       bool root, bool visual, bool target, std::size_t depth)
{
    if (root && type.kind == Kind::Visual) {
        Fail(*frame, node.span, "Visual cannot be a document root");
    }
    if (IsInteractionOwner(type.kind)) {
        if (visual) {
            Fail(*frame, node.span, "Visual subtree cannot contain an interaction owner");
        }
        target = true;
    }
    visual = visual || type.kind == Kind::Visual;
    if (++result_.node_count_ > limits_.nodes) {
        Fail(*frame, node.span, "Expanded node budget exceeded", ModuleErrorCode::Budget);
    }
    CountBytes(*frame, node.span, sizeof(ExpandedNode));
    CountText(*frame, node.span, type.key.module.value);
    ExpandedNode output;
    output.id = {result_.node_count_};
    output.instance = frame->instance;
    output.type = type.key;
    output.span = node.span;
    PropertyWriteSet written;
    for (const auto &property : node.properties) {
        output.properties.push_back(Property(property, frame, false));
        written.Insert(property.property);
    }
    PropertyBinder binder(result_.module_->Catalog(), {});
    try {
        binder.CheckRequired(result_.module_->Catalog()->Identity(type.key), written, node.span);
    } catch (const LoadFailure &error) {
        Fail(*frame, node.span, error.Diagnostic().message);
    }
    if (node.geometry) {
        CountBytes(*frame, node.span, sizeof(BoundGeometry));
        if (const auto *contour = std::get_if<contracts::Contour>(&node.geometry->value)) {
            CountBytes(*frame, node.span, contour->points.size() * sizeof(contracts::LogicalPoint));
        } else {
            const auto &recipe = std::get<AttachedPanelRecipe>(node.geometry->value);
            for (const auto *number : {&recipe.radius, &recipe.neck_width, &recipe.neck_height}) {
                if (const auto *theme = std::get_if<ContourThemeNumber>(number)) {
                    CountText(*frame, node.span, theme->name);
                }
            }
        }
        CountText(*frame, node.span, node.geometry->declaration.module.value);
        if (node.geometry->recipe) {
            CountText(*frame, node.span, node.geometry->recipe->module.value);
        }
        output.geometry = node.geometry;
    }
    Extensions(output, node, frame, visual, target);
    Presentation(output, frame, visual);

    for (const auto &child : node.children) {
        Emit(child, frame, output.children, path, false, visual, target, depth + 1);
    }
    if (!type.allows_children && !output.children.empty()) {
        Fail(*frame, node.span, "Expanded type cannot have children");
    }
    return output;
}

void ComponentExpander::Extensions(ExpandedNode &output, const TypedNode &node, const Frame &frame,
                                   bool visual, bool target)
{
    for (const auto &extension : node.extensions) {
        Check(*frame, extension.span, 0);
        CountBytes(*frame, extension.span, sizeof(ExpandedExtension));
        CountText(*frame, extension.span, extension.key.module.value);
        ExpandedExtension expanded{extension.key, ExpandedStateExtension{}, extension.span};
        if (const auto *state = std::get_if<TypedStateExtension>(&extension.value)) {
            if (!visual || !target) {
                Fail(*frame, extension.span,
                     "State requires a Visual subtree within an interaction owner");
            }
            ExpandedStateExtension rule{state->condition, {}};
            for (const auto &property : state->properties) {
                rule.properties.push_back(Property(property, frame, true));
            }
            expanded.value = std::move(rule);
        } else if (const auto *transition =
                       std::get_if<BoundTransitionExtension>(&extension.value)) {
            CountText(*frame, extension.span, transition->spec.motion);
            CountText(*frame, extension.span, transition->property.key.module.value);
            expanded.value = *transition;
        } else {
            const auto &gesture = std::get<GestureSpec>(extension.value);
            CountText(*frame, extension.span, gesture.action);
            expanded.value = gesture;
        }
        output.extensions.push_back(std::move(expanded));
    }
}

void ComponentExpander::Presentation(const ExpandedNode &node, const Frame &frame, bool visual)
{
    if (visual) {
        for (const auto slot : {DslProperty::Action, DslProperty::Material,
                                DslProperty::BackdropBlur, DslProperty::InputShape}) {
            if (HasProperty(node, slot)) {
                Fail(*frame, node.span, "Property is forbidden within a Visual subtree");
            }
        }
    }
    bool effect{};
    bool window_material{};
    for (const auto &property : node.properties) {
        if (property.property.native_slot == DslProperty::BackdropBlur) {
            const auto *value = std::get_if<PropertyValue>(&property.value);
            effect = !value || std::get<double>(*value) > 0;
        }
        if (property.property.native_slot == DslProperty::Material) {
            const auto *value = std::get_if<PropertyValue>(&property.value);
            // A live value cannot prove that the contour/material combination stays valid.
            window_material = !value || std::get<std::string>(*value) == "window";
        }
    }
    if (effect && ++effects_ > 8) {
        Fail(*frame, node.span, "Expanded surface effect region limit is 8");
    }
    if (node.geometry) {
        GeometryBinder binder(result_.module_->Catalog(), {});
        try {
            binder.CheckUsage(HasProperty(node, DslProperty::SliderPart) ||
                                  HasProperty(node, DslProperty::ScrollPart),
                              window_material, node.span);
        } catch (const LoadFailure &error) {
            Fail(*frame, node.span, error.Diagnostic().message);
        }
    }
}
} // namespace prism::runtime
