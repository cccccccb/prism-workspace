#include "prism/runtime/theme_tokens.hpp"
#include "scene_contour_p.hpp"
#include "scene_p.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
Scene::Node *Scene::AdoptNode(std::unique_ptr<Node> node)
{
    const auto slot = node->id.index;
    if (node_owners_.size() <= slot) {
        node_owners_.resize(slot + 1);
    }
    if (node_owners_[slot]) {
        throw std::logic_error("Duplicate node ownership slot");
    }
    node->scene = this;
    auto *result = node.get();
    node_owners_[slot] = std::move(node);
    return result;
}

Scene::Node *Scene::MakeNode(Blueprint blueprint, std::size_t depth)
{
    auto children = std::move(blueprint.children);
    auto node = MakeShallowNode(std::move(blueprint), depth);
    for (auto &child : children) {
        auto created = MakeNode(std::move(child), depth + 1);
        created->topology.SetParent(node->id);
        node->topology.AppendChild(created->id);
    }
    return node;
}

Scene::Node *Scene::MakeShallowNode(Blueprint blueprint, std::size_t depth,
                                    contracts::NodeId identity)
{
    InitializeNodeModels(blueprint);

    auto node = std::make_unique<Node>();
    auto descriptor = std::make_shared<NodeDescriptor>();
    node->descriptor = descriptor;
    if (node_count_ >= 8192 || depth > 64) {
        throw std::length_error("Scene node limit");
    }
    node->id =
        identity ? identity : contracts::NodeId{static_cast<std::uint32_t>(nodes_.size()), 1};
    if (node->id.index >= 8192) {
        throw std::length_error("Scene node slot limit");
    }
    Node *raw = node.get();
    if (node->id.index >= nodes_.size()) {
        nodes_.resize(node->id.index + 1);
    }
    if (nodes_[node->id.index]) {
        throw std::logic_error("Duplicate scene node identity");
    }
    nodes_[node->id.index] = raw;
    ++node_count_;
    if (blueprint.kind < Kind::Row || blueprint.kind > Kind::Tooltip) {
        throw std::invalid_argument("Invalid Blueprint node kind");
    }
    node->kind = blueprint.kind;
    descriptor->property_contract = std::move(blueprint.property_contract);
    descriptor->model_contract = std::move(blueprint.model_contract);
    descriptor->component_trace = std::move(blueprint.component_trace);
    descriptor->origin = blueprint.origin;
    if (node->descriptor->property_contract &&
        node->descriptor->property_contract->Catalog()
                ->FindType(node->descriptor->property_contract->Type())
                ->kind != node->kind) {
        throw std::invalid_argument("Blueprint primitive does not match its registered type");
    }
    if (blueprint.contour_recipe) {
        if (blueprint.contour || !IsPopupKind(node->kind)) {
            throw std::invalid_argument(
                "Attached panel recipe requires an exclusive Popup/Menu contour");
        }
        node->contour_spec =
            ResolveContourRecipe(*blueprint.contour_recipe, theme_ ? &*theme_ : nullptr);
        node->contour_recipe = std::move(blueprint.contour_recipe);
    }
    if (blueprint.contour) {
        if (!(node->descriptor->property_contract
                  ? node->descriptor->property_contract->Catalog()->SupportsContour(node->kind)
                  : SupportsContour(node->kind))) {
            throw std::invalid_argument("Contour is not supported by this component");
        }
        contracts::ValidateContour(*blueprint.contour);
        node->contour_source =
            std::make_shared<const contracts::Contour>(std::move(*blueprint.contour));
    }
    for (const auto &transition : blueprint.transitions) {
        if (!NodeSupportsTransition(*node, transition.property) ||
            !(blueprint.allowed_properties & PropertyBit(transition.property)) ||
            transition.duration_ms > 10000 ||
            std::any_of(node->descriptor->transitions.begin(), node->descriptor->transitions.end(),
                        [&transition](const TransitionSpec &existing) {
                            return existing.property == transition.property;
                        })) {
            throw std::invalid_argument("Invalid Blueprint transition");
        }
        switch (transition.easing) {
        case animation::Easing::Linear:
        case animation::Easing::EaseInCubic:
        case animation::Easing::EaseOutCubic:
        case animation::Easing::EaseInOutCubic:
            break;
        default:
            throw std::invalid_argument("Invalid Blueprint transition easing");
        }
        if (!transition.motion.empty() &&
            (!contracts::ValidMotionName(transition.motion) || transition.duration_ms != 0 ||
             transition.easing != animation::Easing::Linear || !theme_ ||
             !contracts::FindMotion(theme_->motion, transition.motion))) {
            throw std::invalid_argument("Unknown theme motion: " + transition.motion);
        }
        descriptor->transitions.push_back(transition);
    }
    node->region = std::move(blueprint.region);
    node->region_mounted = blueprint.region_mounted;
    if (!node->region.empty()) {
        if (node->kind != Kind::Box || !regions_.emplace(node->region, node->id).second) {
            throw std::invalid_argument("Invalid or duplicate region wrapper");
        }
    }
    descriptor->allowed_properties = blueprint.allowed_properties;
    if (theme_) {
        node->style.inner_shadow_y = theme_->controls.inner_shadow_y;
    }
    for (const auto &property : blueprint.properties) {
        if (property.id == DslProperty::Material) {
            if (!theme_) {
                throw std::invalid_argument("Material requires a theme snapshot");
            }
            const auto *name = std::get_if<std::string>(&property.value);
            if ((node->contour_source || node->contour_recipe) && name && *name == "window") {
                throw std::invalid_argument("Window material requires the standard frame contour");
            }
            const auto *material = name ? contracts::FindThemeMaterial(*theme_, *name) : nullptr;
            if (!material) {
                throw std::invalid_argument("Unknown theme material");
            }
            const PropertyAssignment values[] = {
                {DslProperty::Background, material->tint},
                {DslProperty::Radius, material->radius},
                {DslProperty::BackdropBlur, material->backdrop_blur},
                {DslProperty::BorderWidth, material->border_width},
                {DslProperty::BorderColor, material->border},
                {DslProperty::ShadowBlur, material->shadow_blur},
                {DslProperty::ShadowY, material->shadow_y},
                {DslProperty::ShadowColor, material->shadow},
                {DslProperty::InnerShadowBlur, material->inner_shadow_blur},
                {DslProperty::InnerShadowY, material->inner_shadow_y},
                {DslProperty::InnerShadowColor, material->inner_shadow},
                {DslProperty::InputShape,
                 std::string(material->input_shape == contracts::ThemeInputShape::Bounds
                                 ? "bounds"
                                 : "visible")}};
            for (const auto &value : values) {
                if (!(node->descriptor->allowed_properties & PropertyBit(value.id)) ||
                    !ValidNodeProperty(*node, value.id, value.value)) {
                    throw std::invalid_argument("Material is not supported by this component");
                }
                node->authored.SetResolved(value.id, value.value);
                ApplyCachedProperty(*node, value.id, value.value);
            }
        }
    }
    for (auto &property : blueprint.properties) {
        if (!ValidNodeProperty(*node, property.id, property.value) ||
            !(node->descriptor->allowed_properties & PropertyBit(property.id))) {
            throw std::invalid_argument("Invalid Blueprint property");
        }
        node->authored.SetResolved(property.id, property.value);
        node->authored.MarkExplicit(property.id);
        ApplyCachedProperty(*node, property.id, property.value);
    }
    for (const auto &ref : blueprint.theme_refs) {
        if (!theme_) {
            throw std::invalid_argument("Theme reference requires a theme snapshot: " + ref.name);
        }
        const auto value = ResolveThemeToken(*theme_, ref.name);
        const auto *descriptor = NodeProperty(*node, ref.target);
        if (!descriptor || !(descriptor->sources & SourceBit(ValueSource::Theme)) || !value ||
            !ValidNodeProperty(*node, ref.target, *value) ||
            !(node->descriptor->allowed_properties & PropertyBit(ref.target))) {
            throw std::invalid_argument("Invalid theme token for property: " + ref.name);
        }
        node->authored.SetResolved(ref.target, *value);
        node->authored.MarkExplicit(ref.target);
        ApplyCachedProperty(*node, ref.target, *value);
        node->authored.AddThemeRef(ref);
    }
    for (auto &binding : blueprint.bindings) {
        const auto *descriptor = NodeProperty(*node, binding.target);
        if (binding.name.empty() || !descriptor ||
            !(descriptor->sources & SourceBit(ValueSource::Model)) ||
            !(node->descriptor->allowed_properties & PropertyBit(binding.target))) {
            throw std::invalid_argument("Invalid Blueprint binding");
        }
        bindings_[binding.name].push_back({node->id, binding.target});
        node->authored.MarkExplicit(binding.target);
    }
    descriptor->bindings = std::move(blueprint.bindings);
    if (blueprint.gesture &&
        (blueprint.kind != Kind::InteractionTarget || !ValidGestureSpec(*blueprint.gesture))) {
        throw std::invalid_argument("Invalid Blueprint gesture");
    }
    if ((node->kind == Kind::TextField || node->kind == Kind::TextArea) &&
        (node->action.empty() || !scene_detail::ValidEditorText(node->kind, node->text))) {
        throw std::invalid_argument(
            "Text editor requires a nonempty action and bounded UTF-8 text");
    }
    node->gesture = std::move(blueprint.gesture);
    if ((node->contour_source || node->contour_recipe) &&
        (!node->slider_part.empty() || !node->scroll_part.empty())) {
        throw std::invalid_argument("Generated slider/scroll parts do not support Contour");
    }
    descriptor->state_rules = std::move(blueprint.state_rules);
    PrepareNodeStates(*node);
    return AdoptNode(std::move(node));
}

Blueprint Scene::CurrentBlueprint(const Node &node) const
{
    Blueprint result;
    result.kind = node.kind;
    result.contour_recipe = node.contour_recipe;
    if (node.contour_source) {
        result.contour = *node.contour_source;
    }
    result.region = node.region;
    result.region_mounted = node.region_mounted;
    result.bindings = node.descriptor->bindings;
    result.transitions = node.descriptor->transitions;
    result.state_rules = node.descriptor->state_rules;
    result.gesture = node.gesture;
    result.allowed_properties = node.descriptor->allowed_properties;
    result.property_contract = node.descriptor->property_contract;
    result.model_contract = node.descriptor->model_contract;
    result.component_trace = node.descriptor->component_trace;
    result.origin = node.descriptor->origin;
    result.theme_refs = node.authored.ThemeRefs();
    for (const auto id : node.authored.Explicit()) {
        if (std::any_of(node.authored.ThemeRefs().begin(), node.authored.ThemeRefs().end(),
                        [id](const ThemeRef &ref) { return ref.target == id; })) {
            continue;
        }
        auto value = CurrentProperty(node, id);
        if (ValidNodeProperty(node, id, value)) {
            result.properties.push_back({id, std::move(value)});
        }
    }
    for (const auto &child : node.Children()) {
        result.children.push_back(CurrentBlueprint(*child));
    }
    return result;
}

} // namespace prism::runtime
