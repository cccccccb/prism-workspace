#include "scene_p.hpp"

namespace prism::runtime {
namespace {
constexpr std::uint32_t EnterKey = 0x28;
constexpr std::uint32_t EscapeKey = 0x29;
constexpr std::uint32_t TabKey = 0x2b;
constexpr std::uint32_t SpaceKey = 0x2c;
constexpr std::string_view kContextPopupSuffix = ":context";
constexpr std::string_view kDefaultContextMenuPopup = "context_menu";

bool MatchesContextPopup(std::string_view popup_for, std::string_view action) noexcept
{
    return popup_for.size() == action.size() + kContextPopupSuffix.size() &&
           popup_for.starts_with(action) && popup_for.ends_with(kContextPopupSuffix);
}
} // namespace

void Scene::MoveInputPointer(contracts::InputSource source, contracts::LogicalPoint point,
                             const std::shared_ptr<const InputSnapshot> &snapshot, bool submitted)
{
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
        return;
    }
    auto &pointers = input_state_->pointers;
    auto current = std::find_if(
        pointers.begin(), pointers.end(),
        [source](const InputState::Pointer &pointer) { return pointer.source == source; });
    const auto viewport = submitted && snapshot ? snapshot->viewport : viewport_;
    const bool inside = (!submitted || snapshot) &&
                        scene_detail::Inside({0, 0, viewport.width, viewport.height}, point);
    const auto hit = InputHit(point, snapshot, submitted);
    const auto id = hit ? hit->node : contracts::NodeId{};
    TrackInputTarget(id);
    if (current == pointers.end()) {
        if (inside) {
            pointers.push_back({source, id, {}, {}, point, true, snapshot, submitted});
        }
    } else {
        current->hovered = id;
        current->position = point;
        current->inside = inside;
        current->snapshot = snapshot;
        current->submitted = submitted;
    }
}

void Scene::LeaveInputPointer(contracts::InputSource source, bool cancel, std::uint64_t time_ns)
{
    for (auto &pointer : input_state_->pointers) {
        if (pointer.source != source) {
            continue;
        }
        pointer.hovered = {};
        pointer.inside = false;
        if (cancel) {
            FinishGesture(pointer.gesture, contracts::GesturePhase::Cancel, time_ns);
            pointer.gesture = 0;
            pointer.captured = {};
            pointer.action.clear();
        }
    }
}

std::optional<Activation>
Scene::HandleInputButton(const contracts::PointerButtonEvent &event,
                         const std::shared_ptr<const InputSnapshot> &snapshot, bool submitted)
{
    if (!std::isfinite(event.position.x) || !std::isfinite(event.position.y)) {
        return std::nullopt;
    }
    auto &pointers = input_state_->pointers;
    auto current = std::find_if(
        pointers.begin(), pointers.end(),
        [&event](const InputState::Pointer &pointer) { return pointer.source == event.source; });
    if (current == pointers.end() && event.state == contracts::ButtonState::Released) {
        return std::nullopt;
    }

    // Wayland buttons carry the adapter's last position. After leave that
    // position is stale; only an enter or motion can restore a captured stream.
    if (current == pointers.end() || current->inside) {
        MoveInputPointer(event.source, event.position, snapshot, submitted);
    }
    if (event.button == contracts::PointerButton::Secondary) {
        if (event.state == contracts::ButtonState::Pressed && root_) {
            std::string_view default_popup;
            bool has_visible_popup = false;
            for (const auto *child : Children(*root_)) {
                if (!IsPopupKind(child->Content().kind) || !child->Content().style.visible ||
                    !IsEnabled(*child)) {
                    continue;
                }
                has_visible_popup = true;
                if (default_popup.empty() &&
                    child->Content().popup_for == kDefaultContextMenuPopup) {
                    default_popup = child->Content().popup_for;
                }
            }
            if (!has_visible_popup) {
                return std::nullopt;
            }

            std::string_view target_popup;
            current = std::find_if(pointers.begin(), pointers.end(),
                                   [&event](const InputState::Pointer &pointer) {
                                       return pointer.source == event.source;
                                   });
            if (current != pointers.end() && current->hovered) {
                for (const auto *node = Find(current->hovered); node && target_popup.empty();
                     node = Parent(*node)) {
                    const std::string_view action = node->Content().action;
                    if (action.empty()) {
                        continue;
                    }
                    for (const auto *child : Children(*root_)) {
                        if (IsPopupKind(child->Content().kind) && child->Content().style.visible &&
                            IsEnabled(*child) &&
                            MatchesContextPopup(child->Content().popup_for, action)) {
                            target_popup = child->Content().popup_for;
                            break;
                        }
                    }
                }
            }
            if (target_popup.empty()) {
                target_popup = default_popup;
            }
            if (!target_popup.empty()) {
                OpenPopupAt(target_popup, event.position, event.source.seat);
            }
        }
        return std::nullopt;
    }
    if (event.button != contracts::PointerButton::Primary) {
        return std::nullopt;
    }
    current = std::find_if(
        pointers.begin(), pointers.end(),
        [&event](const InputState::Pointer &pointer) { return pointer.source == event.source; });
    if (current == pointers.end()) {
        return std::nullopt;
    }

    if (event.state == contracts::ButtonState::Pressed) {
        if (current->captured || !IsInteractive(current->hovered)) {
            return std::nullopt;
        }
        CancelControlCapture(current->hovered);
        current->gesture =
            StartGesture(current->hovered, event.source, false, 0, event.protocol_serial,
                         event.position, event.time_ns, snapshot);
        current->captured = current->hovered;
        current->action = InputAction(*Find(current->captured));
        current->control_revision = ControlRevision(*Find(current->captured));
        SetInputFocus(current->captured, event.source.seat, false);
        return std::nullopt;
    }

    const bool dragged =
        FinishGesture(current->gesture, contracts::GesturePhase::End, event.time_ns);
    std::optional<Activation> activation;
    const auto *node = Find(current->captured);
    if (!dragged && IsInteractive(current->captured) && current->hovered == current->captured &&
        InputAction(*node) == current->action &&
        (!IsControlTarget(node->Content().kind) ||
         ControlRevision(*node) == current->control_revision)) {
        if (!current->action.empty()) {
            activation =
                Activation{node->id, current->action, ClickEventBinding(*node, current->action)};
        }
    }
    current->gesture = 0;
    current->captured = {};
    current->action.clear();
    return activation;
}

std::optional<Activation> Scene::HandleInputKey(const contracts::KeyEvent &event,
                                                const InputSnapshot *snapshot, bool submitted)
{
    if (event.repeat) {
        return std::nullopt;
    }
    const bool down = event.state == contracts::ButtonState::Pressed;
    if (down && event.physical_key == EscapeKey) {
        for (auto &pointer : input_state_->pointers) {
            if (pointer.source.seat == event.source.seat) {
                FinishGesture(pointer.gesture, contracts::GesturePhase::Cancel, event.time_ns);
                pointer.gesture = 0;
                pointer.captured = {};
                pointer.action.clear();
            }
        }
        std::erase_if(input_state_->keys, [&event](const InputState::KeyPress &key) {
            return key.source.seat == event.source.seat;
        });
        for (const auto &touch : input_state_->touches) {
            if (touch.source.seat == event.source.seat) {
                FinishGesture(touch.gesture, contracts::GesturePhase::Cancel, event.time_ns);
            }
        }
        std::erase_if(input_state_->touches, [&event](const InputState::Touch &touch) {
            return touch.source.seat == event.source.seat;
        });
        return std::nullopt;
    }
    if (event.modifiers.control || event.modifiers.alt || event.modifiers.meta) {
        std::erase_if(input_state_->keys, [&event](const InputState::KeyPress &key) {
            return key.source == event.source;
        });
        return std::nullopt;
    }
    if (down && event.physical_key == TabKey) {
        MoveInputFocus(event.source.seat, event.modifiers.shift, snapshot, submitted);
        return std::nullopt;
    }
    if (down && (event.physical_key == 0x4a || event.physical_key == 0x4d ||
                 (event.physical_key >= 0x4f && event.physical_key <= 0x52))) {
        return HandleChoiceKey(event, snapshot, submitted);
    }
    if (event.physical_key != EnterKey && event.physical_key != SpaceKey) {
        return std::nullopt;
    }

    const auto focused_node = ResolveSeatFocus(event.source.seat);
    const auto focus = std::find_if(
        input_state_->focus.begin(), input_state_->focus.end(),
        [&event](const InputState::Focus &item) { return item.seat == event.source.seat; });
    auto &keys = input_state_->keys;
    const auto current =
        std::find_if(keys.begin(), keys.end(), [&event](const InputState::KeyPress &key) {
            return key.source == event.source;
        });
    if (down) {
        if (current != keys.end() || focus == input_state_->focus.end() || !focused_node ||
            !IsInteractive(focused_node) || (submitted && !IsInteractive(focused_node, snapshot))) {
            return std::nullopt;
        }
        const auto *node = Find(focused_node);
        if (node->Content().kind == Kind::Checkbox && event.physical_key != SpaceKey) {
            return std::nullopt;
        }
        CancelControlCapture(focus->node);
        focus->visible = true;
        keys.push_back({event.source, focus->node, event.physical_key,
                        std::string(InputAction(*node)), ControlRevision(*node)});
        return std::nullopt;
    }
    if (current == keys.end() || current->key != event.physical_key) {
        return std::nullopt;
    }

    std::optional<Activation> activation;
    const auto *node = Find(current->node);
    if (focus != input_state_->focus.end() && focus->node == current->node &&
        IsInteractive(current->node) && InputAction(*node) == current->action &&
        (!IsControlTarget(node->Content().kind) ||
         ControlRevision(*node) == current->control_revision) &&
        (!submitted || IsInteractive(current->node, snapshot))) {
        if (!current->action.empty()) {
            activation =
                Activation{node->id, current->action, ClickEventBinding(*node, current->action)};
        }
    }
    keys.erase(current);
    return activation;
}

void Scene::UpdateHoverEvents(InteractionResult &result, const Node *hovered) noexcept
{
    EventBinding next_enter;
    EventBinding next_leave;
    for (const auto *cur = hovered; cur; cur = Parent(*cur)) {
        if (next_enter.Empty() && !cur->Content().events.hover_enter.Empty()) {
            next_enter = cur->Content().events.hover_enter;
        }
        if (next_leave.Empty() && !cur->Content().events.hover_leave.Empty()) {
            next_leave = cur->Content().events.hover_leave;
        }
        if (!next_enter.Empty() && !next_leave.Empty()) {
            break;
        }
    }
    if (next_leave != input_state_->active_hover_leave) {
        if (!input_state_->active_hover_leave.Empty()) {
            result.hover_leave = input_state_->active_hover_leave;
        }
        input_state_->active_hover_leave = std::move(next_leave);
    }
    if (next_enter != input_state_->active_hover_enter) {
        if (!next_enter.Empty()) {
            result.hover_enter = next_enter;
        }
        input_state_->active_hover_enter = std::move(next_enter);
    }
}

InteractionResult Scene::HandleInput(const contracts::WindowEvent &event)
{
    return DispatchInput(event, {}, false);
}

InteractionResult Scene::HandleInput(const contracts::WindowEvent &event,
                                     const std::shared_ptr<const InputSnapshot> &snapshot)
{
    // Native descriptors deliberately have no Scene identity. They must enter
    // through the adopted target gate even for cleanup, never through root input.
    if (snapshot &&
        (!snapshot->scene || (snapshot->scene != input_scene_id_ && !IsInputCleanupEvent(event)))) {
        return {};
    }
    return DispatchInput(event, snapshot, true);
}

InteractionResult Scene::DispatchInput(const contracts::WindowEvent &event,
                                       const std::shared_ptr<const InputSnapshot> &snapshot,
                                       bool submitted)
{
    InteractionResult result;
    const auto previous_pixels = pixels_revision_;
    if (owner_presentation_input_blocked_ && !IsInputCleanupEvent(event)) {
        return result;
    }
    ObserveTooltipInput(event, snapshot, submitted);
    if (HandleOwnerModalInput(event, snapshot, submitted)) {
        result.changed = ReconcileInput() || pixels_revision_ != previous_pixels;
        ResolveInteractionStyles();
        return result;
    }
    if (HandlePopupInput(event, snapshot, submitted)) {
        result.changed = ReconcileInput() || pixels_revision_ != previous_pixels;
        ResolveInteractionStyles();
        const Node *hovered = active_popup_ && !input_state_->pointers.empty()
                                  ? Find(input_state_->pointers.back().hovered)
                                  : nullptr;
        UpdateHoverEvents(result, hovered);
        return result;
    }
    if (HandleScrollInput(event, snapshot, submitted)) {
        result.changed = ReconcileInput() || pixels_revision_ != previous_pixels;
        ResolveInteractionStyles();
        if (animation_state_) {
            animation_state_->DrainWatchEvents(result.watch_events);
        }
        return result;
    }
    if (HandleSliderInput(event, snapshot, submitted)) {
        result.changed = ReconcileInput() || pixels_revision_ != previous_pixels;
        ResolveInteractionStyles();
        return result;
    }
    if (HandleTextInput(event, result, snapshot, submitted)) {
        if (animation_state_ && has_motion_nodes_) {
            const auto now = AnimationNowNs();
            (void)animation_state_->SyncMagnifyPointers(*this, now);
            (void)animation_state_->SyncReactiveBehaviors(*this, now);
            animation_state_->DrainWatchEvents(result.watch_events);
        }
        result.changed = ReconcileInput() || result.changed || pixels_revision_ != previous_pixels;
        return result;
    }
    if (const auto *motion = std::get_if<contracts::PointerMotionEvent>(&event)) {
        MoveInputPointer(motion->source, motion->position, snapshot, submitted);
        for (const auto &pointer : input_state_->pointers) {
            if (pointer.source == motion->source) {
                MoveGesture(pointer.gesture, motion->position, motion->time_ns);
            }
        }
    } else if (const auto *enter = std::get_if<contracts::PointerEnterEvent>(&event)) {
        MoveInputPointer(enter->source, enter->position, snapshot, submitted);
    } else if (const auto *leave = std::get_if<contracts::PointerLeaveEvent>(&event)) {
        LeaveInputPointer(leave->source, false);
    } else if (const auto *cancel = std::get_if<contracts::PointerCancelEvent>(&event)) {
        LeaveInputPointer(cancel->source, true, cancel->time_ns);
    } else if (const auto *button = std::get_if<contracts::PointerButtonEvent>(&event)) {
        result.activation = HandleInputButton(*button, snapshot, submitted);
    } else if (const auto *key = std::get_if<contracts::KeyEvent>(&event)) {
        result.activation = HandleInputKey(*key, snapshot.get(), submitted);
    } else if (const auto *down = std::get_if<contracts::TouchDownEvent>(&event)) {
        HandleTouchDown(*down, snapshot, submitted);
    } else if (const auto *motion = std::get_if<contracts::TouchMotionEvent>(&event)) {
        HandleTouchMotion(*motion, snapshot, submitted);
    } else if (const auto *up = std::get_if<contracts::TouchUpEvent>(&event)) {
        result.activation = HandleTouchUp(*up, snapshot, submitted);
    } else if (const auto *cancel = std::get_if<contracts::TouchCancelEvent>(&event)) {
        CancelTouchInput(cancel->source, cancel->time_ns);
    } else if (const auto *focus = std::get_if<contracts::FocusEvent>(&event)) {
        // Root and native popup share a Scene and seat. An internal keyboard
        // transfer in either direction must preserve its pointer capture.
        if (!focus->focused && (!focus->internal_transfer || !HasPopupSurfacePresentation())) {
            CancelSeatInput(focus->source.seat);
        }
    } else if (std::holds_alternative<contracts::CloseRequestedEvent>(event)) {
        result.changed = CancelInput();
    }

    if (result.activation &&
        HandlePopupActivation(*result.activation, std::visit(
                                                      [](const auto &input) -> std::uint64_t {
                                                          if constexpr (requires {
                                                                            input.source.seat;
                                                                        }) {
                                                              return input.source.seat;
                                                          }
                                                          return 0;
                                                      },
                                                      event))) {
        result.activation.reset();
    }
    if (result.activation) {
        const auto *node = Find(result.activation->node);
        if (node && IsControlTarget(node->Content().kind)) {
            if (!std::holds_alternative<contracts::TouchUpEvent>(event)) {
                result.control_edit = CommitControl(*result.activation);
            }
            result.activation.reset();
        }
    }

    if (animation_state_ && has_motion_nodes_) {
        const auto now = AnimationNowNs();
        (void)animation_state_->SyncMagnifyPointers(*this, now);
        (void)animation_state_->SyncReactiveBehaviors(*this, now);
        animation_state_->DrainWatchEvents(result.watch_events);
    }
    result.changed = ReconcileInput() || result.changed || pixels_revision_ != previous_pixels;
    ResolveInteractionStyles();
    const Node *hovered =
        !input_state_->pointers.empty() ? Find(input_state_->pointers.back().hovered) : nullptr;
    UpdateHoverEvents(result, hovered);
    return result;
}
} // namespace prism::runtime
