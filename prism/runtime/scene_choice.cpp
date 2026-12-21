#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
std::string_view Scene::InputAction(const Node &node) const
{
    if (node.Content().kind == Kind::MenuBack) {
        return "$prism.menu.back";
    }
    if (IsChoiceGroup(node.Content().kind)) {
        return {};
    }
    if (IsChoiceOption(node.Content().kind)) {
        return Parent(node) ? std::string_view(Parent(node)->Content().action) : std::string_view{};
    }
    return node.Content().action;
}

EventBinding Scene::ClickEventBinding(const Node &node, std::string_view fallback_action) const
{
    const Node *owner = IsChoiceOption(node.Content().kind) && Parent(node) ? Parent(node) : &node;
    if (!owner->Content().events.click.Empty()) {
        return owner->Content().events.click;
    }
    if (!owner->Content().events.commit.Empty()) {
        return owner->Content().events.commit;
    }
    return EventBinding::Named(std::string(fallback_action));
}

std::uint64_t Scene::ControlRevision(const Node &node) const
{
    return IsChoiceOption(node.Content().kind) && Parent(node)
               ? Parent(node)->runtime.control_revision
               : node.runtime.control_revision;
}

bool Scene::Selected(const Node &node) const
{
    if (IsChoiceOption(node.Content().kind)) {
        return Parent(node) && !node.Content().option_key.empty() &&
               Parent(node)->Content().selected_key == node.Content().option_key;
    }
    return node.Content().kind == Kind::Checkbox && node.Content().checked;
}

bool Scene::ValidChoiceAssignment(const Node &node, DslProperty property,
                                  const PropertyValue &value) const
{
    if (property == DslProperty::PopupFor || property == DslProperty::ScrollPart ||
        (node.Content().kind == Kind::ScrollView &&
         (property == DslProperty::Clip || property == DslProperty::Overflow ||
          property == DslProperty::Padding || property == DslProperty::PaddingX ||
          property == DslProperty::PaddingY || property == DslProperty::Action))) {
        return false;
    }
    if (!ValidSliderAssignment(node, property, value)) {
        return false;
    }
    if (property == DslProperty::OptionKey ||
        (IsChoiceOption(node.Content().kind) && property == DslProperty::Action)) {
        return false; // Stable identity is fixed at construction, never rebound.
    }
    if (property != DslProperty::SelectedKey) {
        return true;
    }
    const auto *key = std::get_if<std::string>(&value);
    if (!IsChoiceGroup(node.Content().kind) || !key) {
        return false;
    }
    if (key->empty()) {
        return true; // Uninitialized/cleared group waits for authoritative state.
    }
    return std::any_of(Children(node).begin(), Children(node).end(),
                       [key](const auto &child) { return child->Content().option_key == *key; });
}

void Scene::ValidateChoiceTree(const Node &node) const
{
    ValidateChoiceNode(node);
    for (const auto &child : Children(node)) {
        ValidateChoiceTree(*child);
    }
}

void Scene::ValidateChoiceNode(const Node &node) const
{
    if (IsChoiceGroup(node.Content().kind)) {
        if (Children(node).empty() || Children(node).size() > 128 ||
            !node.Content().region.empty()) {
            throw std::invalid_argument(
                "Choice group requires 1..128 direct options, without a region");
        }
        std::set<std::string> keys;
        const auto expected = node.Content().kind == Kind::RadioGroup ? Kind::Radio : Kind::Segment;
        for (const auto &child : Children(node)) {
            if (child->Content().kind != expected ||
                !keys.insert(child->Content().option_key).second) {
                throw std::invalid_argument("Choice group has mixed or duplicate options");
            }
        }
        if (!ValidChoiceAssignment(node, DslProperty::SelectedKey, node.Content().selected_key)) {
            throw std::invalid_argument("Unknown selected choice key");
        }
        for (const Node *parent = Parent(node); parent; parent = Parent(*parent)) {
            if (parent->Content().kind == Kind::Visual || IsChoiceOption(parent->Content().kind)) {
                throw std::invalid_argument("Choice group cannot be nested in an option or Visual");
            }
        }
    }
    if (IsChoiceOption(node.Content().kind)) {
        const auto expected =
            node.Content().kind == Kind::Radio ? Kind::RadioGroup : Kind::SegmentGroup;
        if (!Parent(node) || Parent(node)->Content().kind != expected ||
            !node.Content().region.empty() ||
            !scene_detail::ValidPropertyValue(DslProperty::OptionKey, node.Content().option_key) ||
            !node.Content().action.empty()) {
            throw std::invalid_argument("Choice option requires a group and a stable literal key");
        }
        for (const auto &binding : node.Content().descriptor->bindings) {
            if (binding.target == DslProperty::OptionKey || binding.target == DslProperty::Action) {
                throw std::invalid_argument("Choice identity/action cannot be bound on an option");
            }
        }
        for (const auto &ref : node.Content().authored.ThemeRefs()) {
            if (ref.target == DslProperty::OptionKey || ref.target == DslProperty::Action) {
                throw std::invalid_argument("Choice identity/action cannot come from a theme");
            }
        }
    }
}

std::vector<const Scene::Node *>
Scene::ChoiceOptions(const Node &group, const InputSnapshot *snapshot, bool submitted) const
{
    std::vector<const Node *> options;
    for (const auto &child : Children(group)) {
        if (IsInteractive(child->id) && (!submitted || IsInteractive(child->id, snapshot))) {
            options.push_back(child);
        }
    }
    return options;
}

const Scene::Node *Scene::ChoiceTabStop(const Node &group, const InputSnapshot *snapshot,
                                        bool submitted) const
{
    const auto options = ChoiceOptions(group, snapshot, submitted);
    for (auto *option : options) {
        if (option->Content().option_key == group.Content().selected_key) {
            return option;
        }
    }
    return options.empty() ? nullptr : options.front();
}

std::optional<Activation> Scene::HandleChoiceKey(const contracts::KeyEvent &event,
                                                 const InputSnapshot *snapshot, bool submitted)
{
    const auto focused_node = ResolveSeatFocus(event.source.seat);
    auto *current = focused_node ? Find(focused_node) : nullptr;
    if (!current || !IsChoiceOption(current->Content().kind) || !IsInteractive(current->id)) {
        return std::nullopt;
    }
    auto options = ChoiceOptions(*Parent(*current), snapshot, submitted);
    const auto found = std::find(options.begin(), options.end(), current);
    if (found == options.end()) {
        return std::nullopt;
    }

    auto index = static_cast<std::size_t>(found - options.begin());
    if (event.physical_key == 0x4a) { // Home
        index = 0;
    } else if (event.physical_key == 0x4d) { // End
        index = options.size() - 1;
    } else if (event.physical_key == 0x50 || event.physical_key == 0x52) { // Left / Up
        index = (index + options.size() - 1) % options.size();
    } else {
        index = (index + 1) % options.size();
    }
    auto *next = options[index];
    CancelControlCapture(next->id);
    SetInputFocus(next->id, event.source.seat, true);
    const std::string action(InputAction(*next));
    return Activation{next->id, action, ClickEventBinding(*next, action)};
}
} // namespace prism::runtime
