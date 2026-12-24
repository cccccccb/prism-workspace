#include "prism/runtime/theme_tokens.hpp"
#include "scene_contour_p.hpp"
#include "scene_p.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
Scene::Node Scene::Node::Project(NodeRecords &records) const
{
    Node result(id, records);
    result.revision = revision;
    result.state_values = state_values;
    result.decorative = decorative;
    result.state_owner = state_owner;
    result.topology = topology;
    result.layout = layout;
    result.runtime.editor = runtime.editor.ProjectVisualState();
    result.runtime.text_preparation = runtime.text_preparation;
    result.runtime.interaction = runtime.interaction;
    result.runtime.popup_token = runtime.popup_token;
    result.runtime.popup_anchor = runtime.popup_anchor;
    result.runtime.popup_anchor_rect = runtime.popup_anchor_rect;
    result.runtime.control_revision = runtime.control_revision;
    result.runtime.remount_key = runtime.remount_key;
    return result;
}

Scene::Node *Scene::AdoptNode(std::unique_ptr<Node> node)
{
    const auto slot = node->id.index;
    if (node_owners_.size() <= slot) {
        node_owners_.resize(slot + 1);
    }
    if (node_owners_[slot]) {
        throw std::logic_error("Duplicate node ownership slot");
    }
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

    if (node_count_ >= 8192 || depth > 64) {
        throw std::length_error("Scene node limit");
    }
    const auto id =
        identity ? identity : contracts::NodeId{static_cast<std::uint32_t>(nodes_.size()), 1};
    if (id.index >= 8192) {
        throw std::length_error("Scene node slot limit");
    }
    node_records_->Create(id);
    auto node = std::make_unique<Node>(id, *node_records_);
    auto descriptor = std::make_shared<NodeDescriptor>();
    node->EditContent().descriptor = descriptor;
    Node *raw = node.get();
    if (node->id.index >= nodes_.size()) {
        nodes_.resize(node->id.index + 1);
    }
    if (nodes_[node->id.index]) {
        throw std::logic_error("Duplicate scene node identity");
    }
    nodes_[node->id.index] = raw;
    ++node_count_;
    if (!ui::IsScenePrimitive(blueprint.kind)) {
        throw std::invalid_argument("Invalid Blueprint node kind");
    }
    node->EditContent().kind = blueprint.kind;
    descriptor->source_key = blueprint.source_key;
    descriptor->enter_pose = blueprint.enter_pose;
    descriptor->exit_pose = blueprint.exit_pose;
    descriptor->property_contract = std::move(blueprint.property_contract);
    descriptor->model_contract = std::move(blueprint.model_contract);
    descriptor->component_trace = std::move(blueprint.component_trace);
    descriptor->origin = blueprint.origin;
    if (node->Content().descriptor->property_contract &&
        node->Content()
                .descriptor->property_contract->Catalog()
                ->FindType(node->Content().descriptor->property_contract->Type())
                ->kind != node->Content().kind) {
        throw std::invalid_argument("Blueprint primitive does not match its registered type");
    }
    if (blueprint.contour_recipe) {
        if (blueprint.contour || !IsPopupKind(node->Content().kind)) {
            throw std::invalid_argument(
                "Attached panel recipe requires an exclusive Popup/Menu contour");
        }
        node->EditContent().contour_spec =
            ResolveContourRecipe(*blueprint.contour_recipe, theme_ ? &*theme_ : nullptr);
        node->EditContent().contour_recipe = std::move(blueprint.contour_recipe);
    }
    if (blueprint.contour) {
        if (!(node->Content().descriptor->property_contract
                  ? node->Content().descriptor->property_contract->Catalog()->SupportsContour(
                        node->Content().kind)
                  : SupportsContour(node->Content().kind))) {
            throw std::invalid_argument("Contour is not supported by this component");
        }
        contracts::ValidateContour(*blueprint.contour);
        node->EditContent().contour_source =
            std::make_shared<const contracts::Contour>(std::move(*blueprint.contour));
    }
    for (const auto &transition : blueprint.transitions) {
        if (!NodeSupportsTransition(*node, transition.property) ||
            !(blueprint.allowed_properties & PropertyBit(transition.property)) ||
            transition.duration_ms > 10000 ||
            std::any_of(node->Content().descriptor->transitions.begin(),
                        node->Content().descriptor->transitions.end(),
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
    node->EditContent().region = std::move(blueprint.region);
    node->EditContent().region_mounted = blueprint.region_mounted;
    node->EditContent().presentation_scope_override = blueprint.presentation_scope_override;
    node->EditContent().cache_boundary = blueprint.cache_boundary;
    if (!node->Content().region.empty()) {
        if (node->Content().kind != Kind::Card ||
            !regions_.emplace(node->Content().region, node->id).second) {
            throw std::invalid_argument("Invalid or duplicate region wrapper");
        }
    }
    descriptor->allowed_properties = blueprint.allowed_properties;
    if (theme_) {
        node->EditContent().style.inner_shadow_y =
            contracts::ThemeNumberValue(*theme_, "inner_shadow_y").value_or(1.0);
    }
    for (const auto &property : blueprint.properties) {
        if (property.id == DslProperty::Material) {
            if (!theme_) {
                throw std::invalid_argument("Material requires a theme snapshot");
            }
            const auto *name = std::get_if<std::string>(&property.value);
            if ((node->Content().contour_source || node->Content().contour_recipe) && name &&
                *name == "window") {
                throw std::invalid_argument("Window material requires the standard frame contour");
            }
            const auto *material = name ? contracts::FindThemeMaterial(*theme_, *name) : nullptr;
            if (!material) {
                throw std::invalid_argument("Unknown theme material");
            }
            const PropertyAssignment values[] = {
                {DslProperty::Background, material->tint},
                {DslProperty::CornerRadius, material->radius},
                {DslProperty::BackdropBlur, material->backdrop_blur},
                {DslProperty::BorderWidth, material->border_width},
                {DslProperty::BorderColor, material->border},
                {DslProperty::ShadowBlur, material->shadow_blur},
                {DslProperty::ShadowY, material->shadow_y},
                {DslProperty::ShadowSpread, material->shadow_spread},
                {DslProperty::ShadowStyle,
                 std::string(material->shadow_style == contracts::ShadowStyle::Outer ? "outer"
                                                                                     : "normal")},
                {DslProperty::ShadowColor, material->shadow},
                {DslProperty::InnerShadowBlur, material->inner_shadow_blur},
                {DslProperty::InnerShadowY, material->inner_shadow_y},
                {DslProperty::InnerShadowColor, material->inner_shadow},
                {DslProperty::InputShape,
                 std::string(material->input_shape == contracts::ThemeInputShape::Bounds
                                 ? "bounds"
                                 : "visible")}};
            for (const auto &value : values) {
                if (!(node->Content().descriptor->allowed_properties & PropertyBit(value.id)) ||
                    !ValidNodeProperty(*node, value.id, value.value)) {
                    throw std::invalid_argument("Material is not supported by this component");
                }
                node->EditContent().authored.SetResolved(value.id, value.value);
                ApplyCachedProperty(*node, value.id, value.value);
            }
            auto &style = node->EditContent().style;
            style.ambient_shadow_blur = material->ambient_shadow_blur;
            style.ambient_shadow_y = material->ambient_shadow_y;
            style.ambient_shadow_spread = material->ambient_shadow_spread;
            style.ambient_shadow_color = material->ambient_shadow;
        }
    }
    for (auto &property : blueprint.properties) {
        if (!ValidNodeProperty(*node, property.id, property.value) ||
            !(node->Content().descriptor->allowed_properties & PropertyBit(property.id))) {
            throw std::invalid_argument("Invalid Blueprint property");
        }
        node->EditContent().authored.SetResolved(property.id, property.value);
        node->EditContent().authored.MarkExplicit(property.id);
        ApplyCachedProperty(*node, property.id, property.value);
    }
    for (const auto &ref : blueprint.theme_refs) {
        if (!theme_) {
            throw std::invalid_argument("Theme reference requires a theme snapshot: " + ref.name);
        }
        if (const auto gradient = contracts::ThemeGradientValue(*theme_, ref.name)) {
            if (!(node->Content().descriptor->allowed_properties & PropertyBit(ref.target))) {
                throw std::invalid_argument("Invalid gradient token for property: " + ref.name);
            }
            auto &style = node->EditContent().style;
            if (ref.target == DslProperty::Background) {
                style.background_gradient = *gradient;
            } else if (ref.target == DslProperty::BorderColor) {
                style.border_gradient = *gradient;
            } else if (ref.target == DslProperty::ShadowColor) {
                style.shadow_gradient = *gradient;
            } else {
                throw std::invalid_argument("Gradient token unsupported on property: " + ref.name);
            }
            node->EditContent().authored.MarkExplicit(ref.target);
            node->EditContent().authored.AddThemeRef(ref);
            continue;
        }
        const auto value = ResolveThemeToken(*theme_, ref.name);
        const auto *descriptor = NodeProperty(*node, ref.target);
        if (!descriptor || !(descriptor->sources & SourceBit(ValueSource::Theme)) || !value ||
            !ValidNodeProperty(*node, ref.target, *value) ||
            !(node->Content().descriptor->allowed_properties & PropertyBit(ref.target))) {
            throw std::invalid_argument("Invalid theme token for property: " + ref.name);
        }
        node->EditContent().authored.SetResolved(ref.target, *value);
        node->EditContent().authored.MarkExplicit(ref.target);
        ApplyCachedProperty(*node, ref.target, *value);
        node->EditContent().authored.AddThemeRef(ref);
    }
    for (const auto &spec_ref : blueprint.gradient_specs) {
        if (!(node->Content().descriptor->allowed_properties & PropertyBit(spec_ref.target))) {
            throw std::invalid_argument("Inline gradient unsupported on property");
        }
        const auto resolver = [this](std::string_view token) -> std::optional<contracts::Color> {
            return theme_ ? contracts::ThemeColorValue(*theme_, token) : std::nullopt;
        };
        const auto parsed = contracts::ParseGradientSpec(spec_ref.spec, resolver);
        if (!parsed) {
            throw std::invalid_argument("Invalid gradient specification: " + spec_ref.spec);
        }
        auto &style = node->EditContent().style;
        if (spec_ref.target == DslProperty::Background) {
            style.background_gradient = *parsed;
        } else if (spec_ref.target == DslProperty::BorderColor) {
            style.border_gradient = *parsed;
        } else if (spec_ref.target == DslProperty::ShadowColor) {
            style.shadow_gradient = *parsed;
        } else {
            throw std::invalid_argument("Gradient unsupported on property");
        }
        node->EditContent().authored.MarkExplicit(spec_ref.target);
        node->EditContent().gradient_specs.push_back(spec_ref);
    }
    for (auto &binding : blueprint.bindings) {
        const auto *descriptor = NodeProperty(*node, binding.target);
        if (binding.name.empty() || !descriptor ||
            !(descriptor->sources & SourceBit(ValueSource::Model)) ||
            !(node->Content().descriptor->allowed_properties & PropertyBit(binding.target))) {
            throw std::invalid_argument("Invalid Blueprint binding");
        }
        bindings_[binding.name].push_back({node->id, binding.target});
        node->EditContent().authored.MarkExplicit(binding.target);
    }
    descriptor->bindings = std::move(blueprint.bindings);
    node->EditContent().events = std::move(blueprint.events);
    if (node->Content().action.empty()) {
        const auto &primary = node->Content().events.PrimaryAction();
        if (!primary.Empty()) {
            node->EditContent().action = primary.action_name;
        }
    } else if (node->Content().events.click.Empty()) {
        node->EditContent().events.click = EventBinding::Named(node->Content().action);
    }
    if (blueprint.gesture &&
        (blueprint.kind != Kind::InteractionTarget || !ValidGestureSpec(*blueprint.gesture))) {
        throw std::invalid_argument("Invalid Blueprint gesture");
    }
    if ((node->Content().kind == Kind::TextField || node->Content().kind == Kind::TextArea) &&
        (node->Content().action.empty() ||
         !scene_detail::ValidEditorText(node->Content().kind, node->Content().text))) {
        throw std::invalid_argument(
            "Text editor requires a nonempty action and bounded UTF-8 text");
    }
    node->EditContent().gesture = std::move(blueprint.gesture);
    if ((node->Content().contour_source || node->Content().contour_recipe) &&
        (node->Content().slider_part != SliderPart::None ||
         node->Content().scroll_part != ScrollPart::None)) {
        throw std::invalid_argument("Generated slider/scroll parts do not support Contour");
    }
    // Resolve the default once during construction. Tree validation only reads
    // the prepared value; it must not materialize retained nodes in a view.
    if (node->Content().kind == Kind::Slider &&
        !node->Content().authored.Values().contains(DslProperty::Value)) {
        node->EditContent().value = node->Content().number_domain.minimum;
    }
    descriptor->state_rules = std::move(blueprint.state_rules);
    node->runtime.remount_key = blueprint.remount_key;
    PrepareNodeStates(*node);
    const std::uint64_t source_key = descriptor->source_key;
    if (!descriptor->transitions.empty() || !descriptor->enter_pose.Empty() ||
        !descriptor->exit_pose.Empty()) {
        has_motion_nodes_ = true;
    }
    Node *adopted = AdoptNode(std::move(node));
    if (source_key != 0) {
        keyed_nodes_[source_key] = adopted->id;
    }
    return adopted;
}

Blueprint Scene::CurrentBlueprint(const Node &node) const
{
    Blueprint result;
    result.kind = node.Content().kind;
    result.contour_recipe = node.Content().contour_recipe;
    if (node.Content().contour_source) {
        result.contour = *node.Content().contour_source;
    }
    result.region = node.Content().region;
    result.region_mounted = node.Content().region_mounted;
    result.presentation_scope_override = node.Content().presentation_scope_override;
    result.cache_boundary = node.Content().cache_boundary;
    result.bindings = node.Content().descriptor->bindings;
    result.transitions = node.Content().descriptor->transitions;
    result.state_rules = node.Content().descriptor->state_rules;
    result.enter_pose = node.Content().descriptor->enter_pose;
    result.exit_pose = node.Content().descriptor->exit_pose;
    result.events = node.Content().events;
    result.gesture = node.Content().gesture;
    result.allowed_properties = node.Content().descriptor->allowed_properties;
    result.source_key = node.Content().descriptor->source_key;
    result.remount_key = node.runtime.remount_key;
    result.property_contract = node.Content().descriptor->property_contract;
    result.model_contract = node.Content().descriptor->model_contract;
    result.component_trace = node.Content().descriptor->component_trace;
    result.origin = node.Content().descriptor->origin;
    result.theme_refs = node.Content().authored.ThemeRefs();
    result.gradient_specs = node.Content().gradient_specs;
    for (const auto id : node.Content().authored.Explicit()) {
        if (std::any_of(node.Content().authored.ThemeRefs().begin(),
                        node.Content().authored.ThemeRefs().end(),
                        [id](const ThemeRef &ref) { return ref.target == id; })) {
            continue;
        }
        auto value = CurrentProperty(node, id);
        if (ValidNodeProperty(node, id, value)) {
            result.properties.push_back({id, std::move(value)});
        }
    }
    for (const auto &child : Children(node)) {
        result.children.push_back(CurrentBlueprint(*child));
    }
    return result;
}

} // namespace prism::runtime
