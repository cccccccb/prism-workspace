#include "scene_p.hpp"

namespace prism::runtime {
const PropertyDescriptor *Scene::NodeProperty(const Node &node, DslProperty property) const
{
    return node.Content().descriptor->property_contract
               ? node.Content().descriptor->property_contract->Property(property)
               : FindProperty(property);
}

bool Scene::ValidNodeProperty(const Node &node, DslProperty property,
                              const PropertyValue &value) const
{
    return node.Content().descriptor->property_contract
               ? node.Content().descriptor->property_contract->Validate(property, value)
               : scene_detail::ValidPropertyValue(property, value);
}

bool Scene::NodeSupportsState(const Node &node, DslProperty property) const
{
    return node.Content().descriptor->property_contract
               ? node.Content().descriptor->property_contract->SupportsState(property)
               : SupportsState(node.Content().kind, property);
}

bool Scene::NodeSupportsTransition(const Node &node, DslProperty property) const
{
    return node.Content().descriptor->property_contract
               ? node.Content().descriptor->property_contract->SupportsTransition(property)
               : SupportsTransition(node.Content().kind, property);
}

bool Scene::CanSetNodeProperty(const Node &node, DslProperty property,
                               const PropertyValue &value) const
{
    // Validate the resolved slot before mask arithmetic or typed native access.
    if (!NodeProperty(node, property) || !ValidNodeProperty(node, property, value)) {
        return false;
    }
    const auto &meta = ui::MetaOf(property);
    return property != DslProperty::Material && property != DslProperty::TooltipFor &&
           (node.Content().descriptor->allowed_properties & PropertyBit(property)) &&
           ValidChoiceAssignment(node, property, value) &&
           !(node.decorative && meta.Has(ui::PropFlags::ForbiddenOnDecorative)) &&
           !(meta.Has(ui::PropFlags::VisualOnlyTransform) && node.Content().kind != Kind::Visual) &&
           (property != DslProperty::Text ||
            scene_detail::ValidEditorText(node.Content().kind, value));
}
} // namespace prism::runtime
