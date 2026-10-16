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

void Scene::ValidateTooltipContents(const Node &node, std::size_t &text_bytes,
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
    for (const auto &child : Children(node)) {
        ValidateTooltipContents(*child, text_bytes);
    }
}

void Scene::ValidateTooltipTree() const
{
    std::set<std::string> anchors;
    bool floating = false;
    for (const auto &child : Children(*root_)) {
        if (IsFloatingKind(child->Content().kind)) {
            floating = true;
        } else if (floating) {
            throw std::invalid_argument("Floating declarations must follow root content");
        }
    }
    for (const auto *node : nodes_) {
        if (!node) {
            continue;
        }
        if (node->Content().kind != Kind::Tooltip) {
            if (!node->Content().tooltip_for.empty() ||
                node->Content().authored.Values().contains(DslProperty::TooltipFor) ||
                node->Content().authored.Values().contains(DslProperty::TooltipDelayMs) ||
                DynamicProperty(*node, DslProperty::TooltipFor) ||
                DynamicProperty(*node, DslProperty::TooltipDelayMs)) {
                throw std::invalid_argument("Tooltip properties belong to Tooltip");
            }
            continue;
        }
        if (Parent(*node) != root_ ||
            !ValidPropertyValue(DslProperty::TooltipFor, node->Content().tooltip_for) ||
            !anchors.insert(node->Content().tooltip_for).second ||
            node->Content().style.width <= 0 || node->Content().style.height <= 0 ||
            DynamicProperty(*node, DslProperty::TooltipFor)) {
            throw std::invalid_argument(
                "Tooltip requires a unique literal anchor and explicit size");
        }

        std::size_t matches{};
        for (const auto *anchor : nodes_) {
            if (!anchor || anchor->Content().action != node->Content().tooltip_for) {
                continue;
            }
            if (DynamicProperty(*anchor, DslProperty::Action) ||
                IsFloatingKind(anchor->Content().kind) || IsChoiceGroup(anchor->Content().kind) ||
                anchor->Content().kind == Kind::ScrollView) {
                throw std::invalid_argument("Tooltip anchor must be a fixed action target");
            }
            for (auto *parent = anchor; parent; parent = Parent(*parent)) {
                if (IsFloatingKind(parent->Content().kind) ||
                    parent->Content().kind == Kind::Visual) {
                    throw std::invalid_argument(
                        "Tooltip anchor must belong to normal Scene content");
                }
            }
            ++matches;
        }
        if (matches != 1) {
            throw std::invalid_argument("Tooltip anchor action must resolve exactly once");
        }

        std::size_t text_bytes{};
        ValidateTooltipContents(*node, text_bytes, true);
    }
}
} // namespace prism::runtime
