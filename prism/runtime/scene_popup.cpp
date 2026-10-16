#include "scene_p.hpp"

#include <stdexcept>

namespace prism::runtime {
void Scene::ValidatePopupTree() const
{
    ValidateMenuTree();
    bool declarations = false;
    std::set<std::string> anchors;
    for (const auto &child : Children(*root_)) {
        if (IsFloatingKind(child->Content().kind)) {
            declarations = true;
        } else if (declarations) {
            throw std::invalid_argument("Popup declarations must follow root content");
        }
    }
    for (const auto *node : nodes_) {
        if (!node) {
            continue;
        }
        if (!IsPopupKind(node->Content().kind)) {
            if (!node->Content().popup_for.empty()) {
                throw std::invalid_argument("popupFor belongs to Popup");
            }
            continue;
        }
        if (Parent(*node) != root_ || node->Content().popup_for.empty() ||
            !anchors.insert(node->Content().popup_for).second || node->Content().style.width <= 0 ||
            node->Content().style.height <= 0 || !node->Content().action.empty() ||
            !node->Content().region.empty()) {
            throw std::invalid_argument("Popup requires a unique anchor action and explicit size");
        }
        for (const auto &binding : node->Content().descriptor->bindings) {
            if (binding.target == DslProperty::PopupFor) {
                throw std::invalid_argument("Popup anchor identity must be literal");
            }
        }
        for (const auto &ref : node->Content().authored.ThemeRefs()) {
            if (ref.target == DslProperty::PopupFor) {
                throw std::invalid_argument("Popup anchor identity cannot be themed");
            }
        }
        std::size_t matches = 0;
        for (const auto *anchor : nodes_) {
            if (!anchor || anchor->Content().action != node->Content().popup_for) {
                continue;
            }
            for (auto *parent = anchor; parent; parent = Parent(*parent)) {
                if (parent->Content().kind == Kind::Visual ||
                    (IsPopupKind(parent->Content().kind) && (parent->Content().kind != Kind::Menu ||
                                                             node->Content().kind != Kind::Menu))) {
                    throw std::invalid_argument("Nested popup anchors are not supported yet");
                }
            }
            if (IsControlTarget(anchor->Content().kind)) {
                throw std::invalid_argument("Popup trigger must be an action target");
            }
            ++matches;
        }
        if (matches != 1) {
            throw std::invalid_argument("Popup trigger action must resolve exactly once");
        }
    }
}

std::uint64_t Scene::PopupToken() const noexcept
{
    const auto *node = Find(active_popup_);
    return node && node->runtime.popup_token ? popup_epoch_ : 0;
}

bool Scene::InPopupScope(const Node &node) const
{
    const auto *popup = Find(active_popup_);
    return !popup || DescendantOf(&node, *popup);
}

bool Scene::OpenPopup(contracts::NodeId anchor_id, std::uint64_t seat)
{
    auto *anchor = Find(anchor_id);
    if (OwnerModalToken() || !anchor || !IsInteractive(anchor_id) || Has(dirty_, Dirty::Layout)) {
        return false;
    }
    Node *popup = nullptr;
    for (auto *child : Children(*root_)) {
        if (IsPopupKind(child->Content().kind) &&
            child->Content().popup_for == anchor->Content().action &&
            child->Content().style.visible && child->Content().style.FitsViewport(viewport_) &&
            IsEnabled(*child)) {
            popup = EditNode(child->id);
        }
    }
    if (!popup) {
        return false;
    }
    auto *parent_popup = EditNode(active_popup_);
    const bool submenu = parent_popup && InPopupScope(*anchor) &&
                         parent_popup->Content().kind == Kind::Menu &&
                         popup->Content().kind == Kind::Menu;
    if (submenu &&
        std::any_of(popup_stack_.begin(), popup_stack_.end(),
                    [popup](const PopupFrame &frame) { return frame.node == popup->id; })) {
        return false;
    }
    const auto placement_anchor = submenu ? Find(popup_stack_.front().trigger) : anchor;
    if (!placement_anchor) {
        return false;
    }
    PopupPlacementRequest request{root_->layout.bounds,
                                  placement_anchor->layout.bounds,
                                  {popup->Content().style.width, popup->Content().style.height},
                                  std::min(160.0, popup->Content().style.width),
                                  std::min(80.0, popup->Content().style.height)};
    if (popup->Content().contour_spec) {
        request.gap += contracts::PanelNeckHeight(*popup->Content().contour_spec);
        request.horizontal_alignment = PopupHorizontalAlignment::Center;
    }
    if (!PlacePopup(request)) {
        return false;
    }
    if (!popup_session_) {
        popup_session_ = std::make_unique<PopupSession>(input_scene_id_);
    }

    popup_stack_.reserve(popup_stack_.size() + 1);
    const auto parent_token = submenu ? parent_popup->runtime.popup_token : 0;
    if (!submenu) {
        ClosePopup(PopupCloseReason::Replaced);
    }
    auto token = popup_session_->Open({input_scene_id_, input_scene_id_, anchor_id}, anchor_id,
                                      parent_token);
    if (!token) {
        return false;
    }
    DropPopupSurfaceAdoption();
    CancelInput();
    if (submenu) {
        parent_popup->runtime.popup_token = 0;
        ++parent_popup->revision;
    }
    popup_stack_.push_back({popup->id, anchor_id, *token});
    ++popup_epoch_;
    active_popup_ = popup->id;
    popup_seat_ = seat;
    popup->runtime.popup_token = *token;
    popup->runtime.popup_anchor = popup_stack_.front().trigger;
    ++popup->revision;
    ++transaction_revision_;
    Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
    MoveInputFocus(seat, false);
    return true;
}

bool Scene::ClosePopup(PopupCloseReason reason)
{
    if (!active_popup_) {
        return false;
    }
    DropPopupSurfaceAdoption();
    auto *popup = EditNode(active_popup_);
    const auto anchor_id = popup ? popup->runtime.popup_anchor : contracts::NodeId{};
    if (popup) {
        CancelScrolledInput(*popup);
        popup->runtime.popup_token = 0;
        ++popup->revision;
    }
    if (popup_session_) {
        popup_session_->CloseAll(reason);
        popup_session_->TakeClosures();
    }
    popup_stack_.clear();
    ++popup_epoch_;
    active_popup_ = {};
    ++transaction_revision_;
    Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);

    if (IsInteractive(anchor_id)) {
        SetInputFocus(anchor_id, popup_seat_, true);
    } else {
        SetInputFocus({}, popup_seat_, false);
    }
    return true;
}

void Scene::ReconcilePopup()
{
    if (!active_popup_) {
        return;
    }
    for (const auto &frame : popup_stack_) {
        const auto *popup = Find(frame.node);
        const auto *anchor = Find(frame.trigger);
        if (!popup || !anchor || anchor->Content().action != popup->Content().popup_for) {
            ClosePopup(PopupCloseReason::Unavailable);
            return;
        }
        for (const auto *node : {popup, anchor}) {
            for (auto *parent = node; parent; parent = Parent(*parent)) {
                // Suspended ancestor menus are hidden only by their frontend token.
                if (!parent->Content().enabled || !parent->Content().style.visible ||
                    !parent->Content().style.FitsViewport(viewport_)) {
                    ClosePopup(PopupCloseReason::Unavailable);
                    return;
                }
            }
        }
    }
}

bool Scene::HandlePopupActivation(const Activation &activation, std::uint64_t seat)
{
    auto *node = Find(activation.node);
    if (!node) {
        return false;
    }
    if (node->Content().kind == Kind::MenuBack) {
        BackPopup();
        return true;
    }
    for (const auto &child : Children(*root_)) {
        if (IsPopupKind(child->Content().kind) && child->Content().popup_for == activation.action) {
            OpenPopup(node->id, seat);
            return true;
        }
    }
    if (active_popup_ && InPopupScope(*node) && !IsControlTarget(node->Content().kind)) {
        ClosePopup(PopupCloseReason::Command);
    }
    return false;
}
} // namespace prism::runtime
