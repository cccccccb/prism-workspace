#include "prism/runtime/scene_snapshot.hpp"
#include "prism/runtime/theme_tokens.hpp"
#include "scene_global_validation_p.hpp"
#include "scene_p.hpp"
#include <new>
#include <stdexcept>

namespace prism::runtime {
namespace {
bool Matches(StateCondition condition, const InteractionState &state)
{
    switch (condition) {
    case StateCondition::Selected:
        return state.selected;
    case StateCondition::Hovered:
        return state.hovered;
    case StateCondition::Pressed:
        return state.pressed;
    case StateCondition::Dragging:
        return state.dragging;
    case StateCondition::Captured:
        return state.captured;
    case StateCondition::Disabled:
        return !state.enabled;
    case StateCondition::Focused:
        return state.focused;
    case StateCondition::FocusVisible:
        return state.focusVisible;
    }
    return false;
}

bool ForbiddenDecorationProperty(DslProperty property)
{
    return property == DslProperty::Action || property == DslProperty::Material ||
           property == DslProperty::BackdropBlur || property == DslProperty::InputShape;
}
} // namespace

void Scene::PrepareNodeStates(Node &node)
{
    std::map<DslProperty, std::vector<StateCondition>> writers;
    std::vector<StateRule> resolved_rules;
    resolved_rules.reserve(node.Content().descriptor->state_rules.size());
    for (const auto &rule : node.Content().descriptor->state_rules) {
        if (!ValidStateCondition(rule.condition) ||
            (rule.properties.empty() && rule.theme_refs.empty())) {
            throw std::invalid_argument("Invalid Blueprint state condition or empty rule");
        }

        StateRule resolved{rule.condition, rule.properties, {}};
        for (const auto &ref : rule.theme_refs) {
            if (!theme_) {
                throw std::invalid_argument("State theme reference requires a theme snapshot");
            }
            const auto value = ResolveThemeToken(*theme_, ref.name);
            const auto *descriptor = NodeProperty(node, ref.target);
            if (!descriptor || !(descriptor->sources & SourceBit(ValueSource::Theme)) || !value) {
                throw std::invalid_argument("Unknown state theme token: " + ref.name);
            }
            resolved.properties.push_back({ref.target, *value});
        }
        for (const auto &assignment : resolved.properties) {
            const auto property = assignment.id;
            if (!NodeSupportsState(node, property) ||
                !(node.Content().descriptor->allowed_properties & PropertyBit(property)) ||
                !ValidNodeProperty(node, property, assignment.value)) {
                throw std::invalid_argument("Invalid Blueprint state property");
            }
            auto &conditions = writers[property];
            for (const auto previous : conditions) {
                if (previous == rule.condition || IsFocusCondition(previous) ||
                    IsFocusCondition(rule.condition)) {
                    throw std::invalid_argument("Conflicting Blueprint state writers");
                }
            }
            conditions.push_back(rule.condition);
        }
        resolved_rules.push_back(std::move(resolved));
    }
    if (!resolved_rules.empty()) {
        node.EditContent().resolved_state_rules =
            std::make_shared<const std::vector<StateRule>>(std::move(resolved_rules));
    }
    for (const auto &[property, conditions] : writers) {
        (void)conditions;
        node.state_values.push_back({property, CurrentProperty(node, property)});
    }
}

void Scene::ValidateInteractionTree(const Node &node, const Node *owner, bool decorative) const
{
    ValidateInteractionNode(node, owner, decorative);
    for (const auto *child : Children(node)) {
        ValidateInteractionTree(*child, owner, decorative);
    }
}

void Scene::ValidateInteractionNode(const Node &node, const Node *&owner, bool &decorative) const
{
    if (node.Content().kind == Kind::Visual) {
        if (!Parent(node)) {
            throw std::invalid_argument("Visual cannot be a scene root");
        }
        decorative = true;
    }
    if (IsInteractionOwner(node.Content().kind)) {
        if (decorative) {
            throw std::invalid_argument("InteractionTarget cannot be a Visual descendant");
        }
        owner = &node;
    }
    if (!node.Content().descriptor->state_rules.empty() && (!decorative || !owner)) {
        throw std::invalid_argument("State rules require Visual and an enclosing target");
    }
    if (decorative && !node.Content().region.empty()) {
        throw std::invalid_argument("Visual cannot contain an asynchronous region");
    }

    for (const auto property : node.Content().authored.Explicit()) {
        if ((decorative && ForbiddenDecorationProperty(property)) ||
            (property >= DslProperty::TranslateX && property <= DslProperty::Opacity &&
             node.Content().kind != Kind::Visual)) {
            throw std::invalid_argument("Invalid decoration property scope");
        }
    }
    for (const auto &binding : node.Content().descriptor->bindings) {
        if ((decorative && ForbiddenDecorationProperty(binding.target)) ||
            (binding.target >= DslProperty::TranslateX && binding.target <= DslProperty::Opacity &&
             node.Content().kind != Kind::Visual)) {
            throw std::invalid_argument("Invalid decoration binding scope");
        }
    }
}

void Scene::BindInteractionTree(const Node &node, const Node *owner, bool decorative)
{
    BindInteractionNode(node, owner, decorative);
    for (const auto *child : Children(node)) {
        BindInteractionTree(*child, owner, decorative);
    }
}

void Scene::BindInteractionNode(const Node &node, const Node *&owner, bool &decorative)
{
    if (IsInteractionOwner(node.Content().kind)) {
        owner = &node;
    }
    decorative = decorative || node.Content().kind == Kind::Visual;
    const auto owner_id = owner ? owner->id : contracts::NodeId{};
    if (node.state_owner != owner_id || node.decorative != decorative) {
        auto *editable = EditNode(node.id);
        editable->state_owner = owner_id;
        editable->decorative = decorative;
    }
}

void Scene::PrepareInteractionTree()
{
    GlobalValidation validation;
    while (!AdvanceGlobalValidation(validation)) {
    }
    ValidateScrollTree(*root_);
    ValidateSliderTree(*root_);
    ValidateChoiceTree(*root_);
    ValidateInteractionTree(*root_, nullptr, false);
    BindInteractionTree(*root_, nullptr, false);
    ResolveStateTargets(AnimationNowNs(), false);
}

bool Scene::IsStateProperty(const Node &node, DslProperty property) const noexcept
{
    return std::any_of(
        node.state_values.begin(), node.state_values.end(),
        [property](const PropertyAssignment &value) { return value.id == property; });
}

PropertyValue Scene::EffectiveProperty(const Node &node, DslProperty property) const
{
    for (const auto &value : node.state_values) {
        if (value.id == property) {
            return value.value;
        }
    }
    return CurrentProperty(node, property);
}

void Scene::ResolveNodeStateTargets(Node &node, std::uint64_t now, bool animate) noexcept
{
    if (!node.state_owner || !node.Content().resolved_state_rules) {
        return;
    }
    const auto state = State(node.state_owner);
    const bool visible = IsVisible(node);
    for (auto &target : node.state_values) {
        auto value = CurrentProperty(node, target.id);
        int priority = 0;
        for (const auto &rule : *node.Content().resolved_state_rules) {
            if (!Matches(rule.condition, state) || StatePriority(rule.condition) <= priority) {
                continue;
            }
            for (const auto &assignment : rule.properties) {
                if (assignment.id == target.id) {
                    value = assignment.value;
                    priority = StatePriority(rule.condition);
                    break;
                }
            }
        }
        if (value == target.value) {
            continue;
        }

        bool animated = false;
        if (animate && visible) {
            try {
                animated = RetargetPresentation(node, target.id, target.value, value, now);
            } catch (const std::bad_alloc &) {
                animation_state_->tracks.erase({node.id.index, target.id});
            }
        } else if (animation_state_) {
            animation_state_->tracks.erase({node.id.index, target.id});
        }
        target.value = std::move(value);
        if (visible && !animated) {
            ++node.revision;
            Invalidate(Dirty::Paint);
            RecordAnimationSample(now);
        }
    }
}

void Scene::ResolveStateTargets(std::uint64_t now, bool animate)
{
    if (!state_styles_dirty_) {
        return;
    }
    for (auto *node : nodes_) {
        if (node && !node->state_values.empty()) {
            ResolveNodeStateTargets(*EditNode(node->id), now, animate);
        }
    }
    state_styles_dirty_ = false;
}

void Scene::ApplyProjectedPresentation(const Node &node, const InteractionState &owner_state,
                                       SnapshotNode &snapshot) const
{
    if (!node.state_owner || !node.Content().resolved_state_rules) {
        ApplyPresentation(node, snapshot);
        return;
    }

    bool visual_changed = false;
    for (const auto &target : node.state_values) {
        auto value = CurrentProperty(node, target.id);
        int priority = 0;
        for (const auto &rule : *node.Content().resolved_state_rules) {
            if (!Matches(rule.condition, owner_state) ||
                StatePriority(rule.condition) <= priority) {
                continue;
            }
            for (const auto &assignment : rule.properties) {
                if (assignment.id == target.id) {
                    value = assignment.value;
                    priority = StatePriority(rule.condition);
                    break;
                }
            }
        }

        const AnimationState::Track *track = nullptr;
        if (animation_state_) {
            const auto found = animation_state_->tracks.find({node.id.index, target.id});
            if (found != animation_state_->tracks.end() && found->second->node == node.id) {
                track = found->second.get();
            }
        }

        if (value == target.value) {
            ApplySnapshotProperty(snapshot, target.id, track ? track->presented : target.value);
        } else if (snapshot.style.visible && HasPresentationTransition(node, target.id)) {
            ApplySnapshotProperty(snapshot, target.id, track ? track->presented : target.value);
        } else {
            ApplySnapshotProperty(snapshot, target.id, value);
            visual_changed = true;
        }
    }

    if (animation_state_) {
        for (const auto &spec : node.Content().descriptor->transitions) {
            if (IsStateProperty(node, spec.property)) {
                continue;
            }
            const auto found = animation_state_->tracks.find({node.id.index, spec.property});
            if (found != animation_state_->tracks.end() && found->second->node == node.id) {
                ApplySnapshotProperty(snapshot, spec.property, found->second->presented);
            }
        }
    }

    if (visual_changed && snapshot.style.visible) {
        ++snapshot.revision;
    }
}

void Scene::ResolveInteractionStyles()
{
    ResolveStateTargets(AnimationNowNs(), true);
}

void Scene::ApplySnapshotProperty(SnapshotNode &snapshot, DslProperty property,
                                  const PropertyValue &value) const
{
    switch (property) {
    case DslProperty::Background:
        snapshot.style.background = std::get<contracts::Color>(value);
        break;
    case DslProperty::Foreground:
        snapshot.style.foreground = std::get<contracts::Color>(value);
        break;
    case DslProperty::Value:
        snapshot.value = std::get<double>(value);
        break;
    case DslProperty::TranslateX:
        snapshot.presentation.translate_x = std::get<double>(value);
        break;
    case DslProperty::TranslateY:
        snapshot.presentation.translate_y = std::get<double>(value);
        break;
    case DslProperty::ScaleX:
        snapshot.presentation.scale_x = std::get<double>(value);
        break;
    case DslProperty::ScaleY:
        snapshot.presentation.scale_y = std::get<double>(value);
        break;
    case DslProperty::OriginX:
        snapshot.presentation.origin_x = std::get<double>(value);
        break;
    case DslProperty::OriginY:
        snapshot.presentation.origin_y = std::get<double>(value);
        break;
    case DslProperty::Opacity:
        snapshot.presentation.opacity = std::get<double>(value);
        break;
    default:
        break;
    }
}
} // namespace prism::runtime
