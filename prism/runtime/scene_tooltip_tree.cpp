#include "scene_global_validation_p.hpp"
#include "scene_p.hpp"
#include "tooltip_validation_p.hpp"

#include <set>
#include <stdexcept>
#include <string>

namespace prism::runtime {
namespace {
template <typename Node> bool DynamicProperty(const Node &node, DslProperty id)
{
    for (const auto &binding : node.Content().descriptor->bindings) {
        if (binding.target == id) {
            return true;
        }
    }
    for (const auto &reference : node.Content().authored.ThemeRefs()) {
        if (reference.target == id) {
            return true;
        }
    }
    return false;
}

} // namespace

void Scene::ValidateTooltipContentNode(const Node &node, std::size_t &text_bytes,
                                       bool tooltip_root) const
{
    if ((!tooltip_root && !IsTooltipContentKind(node.Content().kind)) ||
        !node.Content().region.empty() || node.Content().gesture || node.Content().contour_source ||
        node.Content().contour_recipe || !node.Content().action.empty() ||
        node.Content().authored.Values().contains(DslProperty::Action) ||
        DynamicProperty(node, DslProperty::Action) || node.Content().style.material == "window") {
        throw std::invalid_argument("Tooltip content must remain read-only and noninteractive");
    }
    text_bytes += node.Content().text.size();
    if (!ValidTooltipText(node.Content().text) || text_bytes > kMaxTooltipTextBytes) {
        throw std::invalid_argument("Tooltip text requires at most 256 bytes of valid UTF-8");
    }
}

void Scene::ValidateTooltipTree() const
{
    GlobalValidation state;
    state.popups = false;
    while (!AdvanceGlobalValidation(state)) {
    }
}

void Scene::ValidateTooltipNode(const Node &value, GlobalValidation &state) const
{
    const auto *node = &value;
    if (node->Content().kind != Kind::Tooltip) {
        if (!node->Content().tooltip_for.empty() ||
            node->Content().authored.Values().contains(DslProperty::TooltipFor) ||
            node->Content().authored.Values().contains(DslProperty::TooltipDelayMs) ||
            DynamicProperty(*node, DslProperty::TooltipFor) ||
            DynamicProperty(*node, DslProperty::TooltipDelayMs)) {
            throw std::invalid_argument("Tooltip properties belong to Tooltip");
        }
        return;
    }
    if (Parent(*node) != root_ ||
        !ValidPropertyValue(DslProperty::TooltipFor, node->Content().tooltip_for) ||
        !state.tooltip_anchors.insert(node->Content().tooltip_for).second ||
        node->Content().style.width <= 0 || node->Content().style.height <= 0 ||
        DynamicProperty(*node, DslProperty::TooltipFor)) {
        throw std::invalid_argument("Tooltip requires a unique literal anchor and explicit size");
    }

    const auto found = state.actions.find(node->Content().tooltip_for);
    if (found == state.actions.end() || found->second.count != 1) {
        throw std::invalid_argument("Tooltip anchor action must resolve exactly once");
    }
    const auto *anchor = Find(found->second.node);
    if (DynamicProperty(*anchor, DslProperty::Action) || IsFloatingKind(anchor->Content().kind) ||
        IsChoiceGroup(anchor->Content().kind) || anchor->Content().kind == Kind::ScrollView) {
        throw std::invalid_argument("Tooltip anchor must be a fixed action target");
    }
    for (auto *parent = anchor; parent; parent = Parent(*parent)) {
        if (IsFloatingKind(parent->Content().kind) || parent->Content().kind == Kind::Visual) {
            throw std::invalid_argument("Tooltip anchor must belong to normal Scene content");
        }
    }
}
} // namespace prism::runtime
