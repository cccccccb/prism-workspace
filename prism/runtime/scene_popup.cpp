#include "scene_global_validation_p.hpp"
#include "scene_p.hpp"

#include <stdexcept>

namespace prism::runtime {
void Scene::ValidatePopupNode(const Node &value, GlobalValidation &state) const
{
    const auto *node = &value;
    if (!IsPopupKind(node->Content().kind)) {
        if (!node->Content().popup_for.empty()) {
            throw std::invalid_argument("popupFor belongs to Popup");
        }
        return;
    }
    const auto &style = node->Content().style;
    const bool valid_width = style.width > 0 || style.max_width > 0;
    const bool valid_height = style.height > 0 || style.max_height > 0;
    if (Parent(*node) != root_ || node->Content().popup_for.empty() ||
        !state.popup_anchors.insert(node->Content().popup_for).second || !valid_width ||
        !valid_height || !node->Content().action.empty() || !node->Content().region.empty()) {
        throw std::invalid_argument("Popup requires a unique anchor action and bounded size");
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
    const auto found = state.actions.find(node->Content().popup_for);
    if (found == state.actions.end()) {
        // Dynamic loops (e.g. plugin slots) may temporarily render zero triggers until populated.
        return;
    }
    const auto *anchor = Find(found->second.node);
    for (auto *parent = anchor; parent; parent = Parent(*parent)) {
        if (parent->Content().kind == Kind::Visual) {
            throw std::invalid_argument("Popup anchor cannot be inside a decorative Visual");
        }
    }
    if (anchor && IsControlTarget(anchor->Content().kind)) {
        throw std::invalid_argument("Popup trigger must be an action target");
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
    constexpr std::size_t kMaxOverlayStackDepth = 4;
    auto *anchor = Find(anchor_id);
    if (!anchor || !IsInteractive(anchor_id) || Has(dirty_, Dirty::Layout)) {
        return false;
    }
    if (OwnerModalToken() && !InOwnerModalScope(*anchor)) {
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
    const bool nested = parent_popup && InPopupScope(*anchor);
    if (nested) {
        if (popup_stack_.size() >= kMaxOverlayStackDepth ||
            std::any_of(popup_stack_.begin(), popup_stack_.end(),
                        [popup](const PopupFrame &frame) { return frame.node == popup->id; })) {
            return false;
        }
    }
    const auto placement_anchor =
        (nested && popup_stack_.front().trigger) ? Find(popup_stack_.front().trigger) : anchor;
    if (!placement_anchor) {
        return false;
    }
    const auto &style = popup->Content().style;
    const double desired_w =
        style.width > 0.0 ? style.width : (style.min_width > 0.0 ? style.min_width : 1.0);
    const double desired_h =
        style.height > 0.0 ? style.height : (style.min_height > 0.0 ? style.min_height : 1.0);
    PopupPlacementRequest request{root_->layout.bounds,
                                  placement_anchor->layout.bounds,
                                  {desired_w, desired_h},
                                  0.0,
                                  0.0,
                                  8.0,
                                  style.popup_gap,
                                  style.popup_placement,
                                  style.popup_anchor_align};
    if (popup->Content().contour_spec) {
        request.gap += contracts::PanelNeckHeight(*popup->Content().contour_spec);
    }
    if (!PlacePopup(request)) {
        return false;
    }
    if (!popup_session_) {
        popup_session_ = std::make_unique<PopupSession>(input_scene_id_);
    }

    popup_stack_.reserve(popup_stack_.size() + 1);
    const auto parent_token = nested ? parent_popup->runtime.popup_token : 0;
    if (!nested) {
        ClosePopup(PopupCloseReason::Replaced);
    }
    auto token = popup_session_->Open({input_scene_id_, input_scene_id_, anchor_id}, anchor_id,
                                      parent_token);
    if (!token) {
        return false;
    }
    DropPopupSurfaceAdoption();
    CancelInput();
    if (nested) {
        parent_popup->runtime.popup_token = 0;
        ++parent_popup->revision;
    }
    popup_stack_.push_back({popup->id, anchor_id, *token});
    ++popup_epoch_;
    active_popup_ = popup->id;
    popup_seat_ = seat;
    popup->runtime.popup_token = *token;
    popup->runtime.popup_anchor = popup_stack_.front().trigger;
    popup->runtime.popup_anchor_rect.reset();
    ++popup->revision;
    ++transaction_revision_;
    Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
    MoveInputFocus(seat, false);
    return true;
}

bool Scene::OpenPopupAt(std::string_view popup_for, contracts::LogicalPoint point,
                        std::uint64_t seat)
{
    if (!root_ || popup_for.empty() || Has(dirty_, Dirty::Layout) || !std::isfinite(point.x) ||
        !std::isfinite(point.y)) {
        return false;
    }
    Node *popup = nullptr;
    for (auto *child : Children(*root_)) {
        if (IsPopupKind(child->Content().kind) && child->Content().popup_for == popup_for &&
            child->Content().style.visible && child->Content().style.FitsViewport(viewport_) &&
            IsEnabled(*child)) {
            popup = EditNode(child->id);
            break;
        }
    }
    if (!popup) {
        return false;
    }

    const auto &avail = root_->layout.bounds;
    const double clamped_x =
        std::clamp(point.x, avail.x, std::max(avail.x, avail.x + avail.width - 1.0));
    const double clamped_y =
        std::clamp(point.y, avail.y, std::max(avail.y, avail.y + avail.height - 1.0));
    const contracts::LogicalRect anchor_rect{clamped_x, clamped_y, 1.0, 1.0};
    const auto &style = popup->Content().style;
    const double desired_w =
        style.width > 0.0 ? style.width : (style.min_width > 0.0 ? style.min_width : 1.0);
    const double desired_h =
        style.height > 0.0 ? style.height : (style.min_height > 0.0 ? style.min_height : 1.0);
    const auto placement_mode = style.popup_placement == ui::PopupPlacement::Auto
                                    ? ui::PopupPlacement::AtCursor
                                    : style.popup_placement;
    PopupPlacementRequest request{
        avail,           anchor_rect,    {desired_w, desired_h},  0.0, 0.0, 8.0,
        style.popup_gap, placement_mode, style.popup_anchor_align};
    if (!PlacePopup(request)) {
        return false;
    }
    if (!popup_session_) {
        popup_session_ = std::make_unique<PopupSession>(input_scene_id_);
    }

    ClosePopup(PopupCloseReason::Replaced);
    auto token = popup_session_->Open({input_scene_id_, input_scene_id_, popup->id}, {}, 0);
    if (!token) {
        return false;
    }
    DropPopupSurfaceAdoption();
    CancelInput();
    popup_stack_.push_back({popup->id, {}, *token});
    ++popup_epoch_;
    active_popup_ = popup->id;
    popup_seat_ = seat;
    popup->runtime.popup_token = *token;
    popup->runtime.popup_anchor = {};
    popup->runtime.popup_anchor_rect = anchor_rect;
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
        popup->runtime.popup_anchor_rect.reset();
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
        if (!popup) {
            ClosePopup(PopupCloseReason::Unavailable);
            return;
        }
        const auto *anchor = frame.trigger ? Find(frame.trigger) : nullptr;
        const bool coord_anchored = !frame.trigger && popup->runtime.popup_anchor_rect.has_value();
        if (!coord_anchored &&
            (!anchor || anchor->Content().action != popup->Content().popup_for)) {
            ClosePopup(PopupCloseReason::Unavailable);
            return;
        }
        for (const auto *node : {popup, anchor}) {
            if (!node) {
                continue;
            }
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
            const bool same_trigger = active_popup_ == child->id && !popup_stack_.empty() &&
                                      popup_stack_.back().trigger == node->id;
            if (same_trigger) {
                ClosePopup(PopupCloseReason::Command);
                return true;
            }
            OpenPopup(node->id, seat);
            // Deliver Popup open triggers to the module so shared popovers receive item arguments.
            return child->Content().kind != Kind::Popup;
        }
    }
    if (active_popup_ && InPopupScope(*node) && !IsControlTarget(node->Content().kind)) {
        const auto *active_node = Find(active_popup_);
        const bool is_menu_dismiss = (active_node && active_node->Content().kind == Kind::Menu) ||
                                     node->Content().kind == Kind::MenuItem;
        if (is_menu_dismiss) {
            ClosePopup(PopupCloseReason::Command);
        }
    }
    return false;
}

std::string Scene::ActivePopupFor() const
{
    const auto *popup = Find(active_popup_);
    return popup ? popup->Content().popup_for : std::string{};
}

std::uint64_t Scene::ActivePopupAnchorKey() const
{
    if (popup_stack_.empty() || !popup_stack_.front().trigger) {
        return 0;
    }
    const auto *anchor = Find(popup_stack_.front().trigger);
    return (anchor && anchor->Content().descriptor) ? anchor->Content().descriptor->source_key : 0;
}

bool Scene::OpenPopupByFor(std::string_view popup_for, std::uint64_t seat,
                           std::uint64_t preferred_anchor_key)
{
    if (!root_ || popup_for.empty()) {
        return false;
    }
    if (preferred_anchor_key != 0) {
        const auto keyed = keyed_nodes_.find(preferred_anchor_key);
        if (keyed != keyed_nodes_.end()) {
            const auto *node = Find(keyed->second);
            if (node && node->Content().action == popup_for && IsInteractive(node->id)) {
                return OpenPopup(node->id, seat);
            }
        }
    }
    for (const auto *node : nodes_) {
        if (node && node->Content().action == popup_for && IsInteractive(node->id)) {
            return OpenPopup(node->id, seat);
        }
    }
    const auto &avail = root_->layout.bounds;
    return OpenPopupAt(popup_for, {avail.x + avail.width / 2.0, avail.y + avail.height / 2.0},
                       seat);
}

bool Scene::TogglePopupByFor(std::string_view popup_for, std::uint64_t seat)
{
    if (!root_ || popup_for.empty()) {
        return false;
    }
    if (ActivePopupFor() == popup_for) {
        return ClosePopup(PopupCloseReason::Command);
    }
    return OpenPopupByFor(popup_for, seat);
}

std::optional<Scene::FocusedTextState> Scene::FocusedTextSnapshot() const
{
    if (!input_state_) {
        return std::nullopt;
    }
    for (const auto &focus : input_state_->focus) {
        const auto *node = Find(focus.node);
        if (node &&
            (node->Content().kind == Kind::TextField || node->Content().kind == Kind::TextArea) &&
            !node->Content().action.empty()) {
            const auto &editor = node->runtime.editor;
            return FocusedTextState{node->Content().action, focus.seat,      focus.visible,
                                    editor.Cursor(),        editor.Anchor(), editor.scroll_x,
                                    editor.scroll_y};
        }
    }
    return std::nullopt;
}

bool Scene::RestoreFocusedText(const FocusedTextState &state)
{
    if (!root_ || state.action.empty()) {
        return false;
    }
    for (const auto *node : nodes_) {
        if (node && node->Content().action == state.action && IsInteractive(node->id)) {
            if (auto *editable = EditNode(node->id)) {
                auto &editor = editable->runtime.editor;
                editor.Select(state.anchor, false);
                editor.Select(state.cursor, true);
                editor.scroll_x = state.scroll_x;
                editor.scroll_y = state.scroll_y;
                editor.reveal = true;
            }
            SetInputFocus(node->id, state.seat, state.visible);
            RefreshInputStates();
            return true;
        }
    }
    return false;
}
} // namespace prism::runtime
