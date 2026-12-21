#pragma once

#include "prism/contracts/gradient.hpp"
#include "prism/runtime/property.hpp"
#include "prism/runtime/scene.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "prism/ui/ui_schema.hpp"

#include <optional>

namespace prism::runtime {

struct Scene::PropertyBinder {
    struct Impl;
    static void ApplyToNode(Scene::Node &node, DslProperty id, const PropertyValue &value);
    static std::optional<PropertyValue> ReadFromNode(const Scene::Node &node, DslProperty id);
    static void ApplyToSnapshot(SnapshotNode &snapshot, DslProperty id, const PropertyValue &value);
    static void AssignGradient(Style &style, DslProperty id,
                               std::optional<contracts::Gradient> grad);
};

} // namespace prism::runtime
