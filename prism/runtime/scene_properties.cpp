#include "property_bindings_p.hpp"
#include "scene_p.hpp"

#include <string>

namespace prism::runtime {

void Scene::ApplyCachedProperty(Node &node, DslProperty id, const PropertyValue &value)
{
    PropertyBinder::ApplyToNode(node, id, value);
}

PropertyValue Scene::CurrentProperty(const Node &node, DslProperty id) const
{
    if (auto bound = PropertyBinder::ReadFromNode(node, id)) {
        return std::move(*bound);
    }

    const auto &content = node.Content();
    const auto found = content.authored.Values().find(id);
    if (found != content.authored.Values().end()) {
        return found->second;
    }

    const auto *spec = FindProperty(id);
    if (!spec) {
        return 0.0;
    }
    if (spec->stored_type == StoredValueType::String) {
        return std::string{};
    }
    if (spec->stored_type == StoredValueType::Color) {
        return contracts::Color{0, 0, 0, 0};
    }
    if (spec->stored_type == StoredValueType::Boolean) {
        return false;
    }
    return 0.0;
}

} // namespace prism::runtime
