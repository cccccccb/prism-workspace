#pragma once
#include "scene_global_validation_p.hpp"

namespace prism::runtime {
struct Scene::BindingProjection {
    enum class Phase { Models, Targets, ApplyModels, ApplyTargets, Tooltips, Done };

    struct Target {
        contracts::NodeId node;
        DslProperty property;
        const PropertyValue *value{};
    };

    explicit BindingProjection(const BindingValues &source) : values(source), entry(values.begin())
    {
        tooltips.popups = false;
    }

    BindingValues values;
    BindingValues::const_iterator entry;
    Phase phase{Phase::Models};
    std::size_t target{}, constraint{}, cursor{};
    std::vector<Target> targets;
    GlobalValidation tooltips;
};
} // namespace prism::runtime
