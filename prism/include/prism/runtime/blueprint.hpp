#pragma once
#include "prism/runtime/component_contract.hpp"

#include "prism/contracts/contour.hpp"
#include "prism/runtime/contour_recipe.hpp"
#include "prism/runtime/event_binding.hpp"
#include "prism/runtime/gesture_spec.hpp"
#include "prism/runtime/lifecycle_motion.hpp"
#include "prism/runtime/magnify_spec.hpp"
#include "prism/runtime/reactive_signal.hpp"
#include <memory>
#include <optional>

#include "prism/runtime/property.hpp"
#include "prism/runtime/state_rule.hpp"
#include "prism/runtime/transition_spec.hpp"
#include "prism/ui/ui_control_schema.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace prism::runtime {
class NodePropertyContract;

using Kind = prism::ui::ControlKind;

using prism::ui::IsChoiceGroup;
using prism::ui::IsChoiceOption;
using prism::ui::IsControlTarget;
using prism::ui::IsFloatingKind;
using prism::ui::IsInteractionOwner;
using prism::ui::IsMenuRow;
using prism::ui::IsPopupKind;

struct Blueprint {
    Kind kind{Kind::Card};
    std::optional<contracts::Contour> contour;
    std::optional<AttachedPanelRecipe> contour_recipe;
    std::string region;
    bool region_mounted{false};
    std::vector<PropertyAssignment> properties;
    std::vector<PropertyBinding> bindings;
    std::vector<ThemeRef> theme_refs;
    std::vector<GradientTemplateRef> gradient_templates;
    std::vector<TransitionSpec> transitions;
    std::vector<StateRule> state_rules;
    LifecyclePose enter_pose;
    LifecyclePose exit_pose;
    MagnifySpec magnify;
    std::vector<ReactiveBehaviorSpec> behaviors;
    EventBindings events;
    std::optional<GestureSpec> gesture;
    PropertyMask allowed_properties{PropertyMask::All()};
    std::uint64_t source_key{0};
    std::uint64_t remount_key{0};
    std::vector<Blueprint> children;
    std::shared_ptr<const NodePropertyContract> property_contract;
    std::shared_ptr<const ComponentModelContract> model_contract;
    std::shared_ptr<const ComponentTrace> component_trace;
    std::optional<ComponentNodeOrigin> origin;
    std::optional<bool> presentation_scope_override;
    bool cache_boundary{false};
};

} // namespace prism::runtime
