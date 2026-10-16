#include "scene_p.hpp"

namespace prism::runtime {
const PropertyDescriptor *Scene::NodeProperty(const Node &node, DslProperty property) const
{
    return node.descriptor->property_contract
               ? node.descriptor->property_contract->Property(property)
               : FindProperty(property);
}

bool Scene::ValidNodeProperty(const Node &node, DslProperty property,
                              const PropertyValue &value) const
{
    return node.descriptor->property_contract
               ? node.descriptor->property_contract->Validate(property, value)
               : scene_detail::ValidPropertyValue(property, value);
}

bool Scene::NodeSupportsState(const Node &node, DslProperty property) const
{
    return node.descriptor->property_contract
               ? node.descriptor->property_contract->SupportsState(property)
               : SupportsState(node.kind, property);
}

bool Scene::NodeSupportsTransition(const Node &node, DslProperty property) const
{
    return node.descriptor->property_contract
               ? node.descriptor->property_contract->SupportsTransition(property)
               : SupportsTransition(node.kind, property);
}

bool Scene::CanSetNodeProperty(const Node &node, DslProperty property,
                               const PropertyValue &value) const
{
    // Validate the resolved slot before mask arithmetic or typed native access.
    if (!NodeProperty(node, property) || !ValidNodeProperty(node, property, value)) {
        return false;
    }
    return property != DslProperty::Material && property != DslProperty::TooltipFor &&
           (node.descriptor->allowed_properties & PropertyBit(property)) &&
           ValidChoiceAssignment(node, property, value) &&
           !(node.decorative &&
             (property == DslProperty::Action || property == DslProperty::BackdropBlur ||
              property == DslProperty::InputShape)) &&
           !((property >= DslProperty::TranslateX && property <= DslProperty::Opacity) &&
             node.kind != Kind::Visual) &&
           (property != DslProperty::Text || scene_detail::ValidEditorText(node.kind, value));
}
} // namespace prism::runtime
