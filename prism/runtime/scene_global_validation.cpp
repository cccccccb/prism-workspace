#include "scene_global_validation_p.hpp"
#include "scene_p.hpp"

#include <stdexcept>

namespace prism::runtime {
bool Scene::AdvanceGlobalValidation(GlobalValidation &state) const
{
    using Phase = GlobalValidation::Phase;
    if (state.phase == Phase::Done) {
        return true;
    }
    if (state.phase == Phase::MenuGraph && state.popups) {
        if (state.unwinding) {
            if (state.graph_path.empty()) {
                state.unwinding = false;
            } else {
                state.graph_colors[state.graph_path.back().index] = 2;
                state.graph_path.pop_back();
            }
            return false;
        }
        if (state.graph_node) {
            const auto *current = Find(state.graph_node);
            auto &color = state.graph_colors[current->id.index];
            if (color == 1) {
                throw std::invalid_argument("Menu anchor graph cannot contain cycles");
            }
            if (color == 2) {
                state.graph_node = {};
                state.unwinding = true;
                return false;
            }
            color = 1;
            state.graph_path.push_back(current->id);
            const auto trigger = state.actions.find(current->Content().popup_for);
            const auto owner = trigger == state.actions.end()
                                   ? contracts::NodeId{}
                                   : state.popup_owners.at(trigger->second.node.index);
            if (owner && !state.back_entries.contains(current->id.index)) {
                throw std::invalid_argument("Submenu needs an explicit MenuBack entry");
            }
            state.graph_node = owner;
            state.unwinding = !owner;
            return false;
        }
    }
    if (state.phase == Phase::Floating) {
        const auto children = Children(*root_);
        if (state.cursor < children.size()) {
            const auto *child = children[state.cursor++];
            if (IsFloatingKind(child->Content().kind)) {
                state.floating = true;
            } else if (state.floating) {
                throw std::invalid_argument("Floating declarations must follow root content");
            }
            return false;
        }
    } else if (state.cursor < nodes_.size()) {
        const auto *node = nodes_[state.cursor++];
        if (!node) {
            return false;
        }
        switch (state.phase) {
        case Phase::Index: {
            auto &action = state.actions[node->Content().action];
            action.node = node->id;
            ++action.count;
            auto *owner = Parent(*node);
            while (owner && !IsPopupKind(owner->Content().kind)) {
                owner = Parent(*owner);
            }
            state.popup_owners[node->id.index] = owner ? owner->id : contracts::NodeId{};
            if (node->Content().kind == Kind::MenuBack) {
                for (auto *parent = Parent(*node); parent; parent = Parent(*parent)) {
                    state.back_entries.insert(parent->id.index);
                }
            }
            break;
        }
        case Phase::MenuRows:
            if (state.popups && IsMenuRow(node->Content().kind)) {
                const auto *owner = Find(state.popup_owners.at(node->id.index));
                if (!owner || owner->Content().kind != Kind::Menu ||
                    (node->Content().kind == Kind::MenuItem && node->Content().action.empty()) ||
                    (node->Content().kind == Kind::MenuBack && !node->Content().action.empty())) {
                    throw std::invalid_argument(
                        "Menu rows require a Menu and a valid command role");
                }
            }
            break;
        case Phase::MenuGraph:
            if (state.popups && node->Content().kind == Kind::Menu &&
                state.graph_colors[node->id.index] != 2) {
                state.graph_node = node->id;
            }
            break;
        case Phase::Popup:
            if (state.popups) {
                ValidatePopupNode(*node, state);
            }
            break;
        case Phase::Tooltip:
            if (state.tooltips) {
                ValidateTooltipNode(*node, state);
            }
            break;
        case Phase::Contents:
            if (state.tooltips) {
                auto *owner = node;
                while (owner && owner->Content().kind != Kind::Tooltip) {
                    owner = Parent(*owner);
                }
                if (owner) {
                    ValidateTooltipContentNode(*node, state.tooltip_bytes[owner->id.index],
                                               owner == node);
                }
            }
            break;
        case Phase::Floating:
        case Phase::Done:
            throw std::logic_error("Invalid global validation phase");
        }
        return false;
    }

    state.cursor = 0;
    state.phase = static_cast<Phase>(static_cast<unsigned>(state.phase) + 1);
    if (!state.popups && state.phase == Phase::MenuRows) {
        state.phase = Phase::Floating;
    }
    if (!state.popups && state.phase == Phase::Popup) {
        state.phase = Phase::Tooltip;
    }
    return state.phase == Phase::Done;
}
} // namespace prism::runtime
