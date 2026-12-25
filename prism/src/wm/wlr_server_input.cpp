#include "wlr_server_internal.hpp"
#include "wlr_shortcuts.hpp"

#include <linux/input-event-codes.h>

namespace prism::wm {
void WlrServer::HandleNewInput(struct wlr_input_device *device)
{
    if (!device) {
        return;
    }

    if (device->type == WLR_INPUT_DEVICE_KEYBOARD) {
        auto *wlr_kbd = wlr_keyboard_from_input_device(device);
        const bool virtual_keyboard = wlr_input_device_get_virtual_keyboard(device) != nullptr;
        if (!virtual_keyboard) {
            struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
            struct xkb_keymap *keymap =
                context ? xkb_keymap_new_from_names(context, nullptr, XKB_KEYMAP_COMPILE_NO_FLAGS)
                        : nullptr;
            if (!keymap || !wlr_keyboard_set_keymap(wlr_kbd, keymap)) {
                PRISM_LOG_ERROR("WLR-INPUT", "Failed to configure keyboard keymap");
            }
            if (keymap) {
                xkb_keymap_unref(keymap);
            }
            if (context) {
                xkb_context_unref(context);
            }
        }

        wlr_keyboard_set_repeat_info(wlr_kbd, 25, 600);
        auto binding = std::make_unique<WlrKeyboardBinding>();
        binding->server = this;
        binding->keyboard = wlr_kbd;
        binding->key.notify = handle_keyboard_key;
        binding->modifiers.notify = handle_keyboard_modifiers;
        binding->keymap.notify = handle_keyboard_keymap;
        binding->destroy.notify = handle_keyboard_destroy;
        wl_signal_add(&wlr_kbd->events.key, &binding->key);
        wl_signal_add(&wlr_kbd->events.modifiers, &binding->modifiers);
        wl_signal_add(&wlr_kbd->events.keymap, &binding->keymap);
        wl_signal_add(&device->events.destroy, &binding->destroy);
        keyboards_.push_back(std::move(binding));
        if (wlr_kbd->keymap) {
            HandleKeyboardKeymap(keyboards_.back().get());
        }
        PRISM_LOG_INFO("WLR-INPUT", "Keyboard attached: %s",
                       device->name ? device->name : "unknown");
    } else if (device->type == WLR_INPUT_DEVICE_TOUCH) {
        AttachTouchDevice(wlr_touch_from_input_device(device));
    } else if (device->type == WLR_INPUT_DEVICE_POINTER) {
        if (std::any_of(pointers_.begin(), pointers_.end(),
                        [device](const auto &p) { return p->device == device; })) {
            return;
        }
        wlr_cursor_attach_input_device(cursor_, device);
        pointers_.push_back(std::make_unique<WlrPointerBinding>(this, device));
        PRISM_LOG_INFO("WLR-INPUT", "Pointer/Touchpad attached: %s",
                       device->name ? device->name : "unknown");
    }
}

void WlrServer::HandleNewVirtualKeyboard(wlr_virtual_keyboard_v1 *keyboard)
{
    if (!keyboard || (keyboard->seat && keyboard->seat != seat_)) {
        return;
    }

    HandleNewInput(&keyboard->keyboard.base);
}

void WlrServer::HandleNewVirtualPointer(wlr_virtual_pointer_v1_new_pointer_event *event)
{
    if (!event || !event->new_pointer ||
        (event->suggested_seat && event->suggested_seat != seat_)) {
        return;
    }

    auto *device = &event->new_pointer->pointer.base;
    HandleNewInput(device);
    if (event->suggested_output && wlr_output_layout_get(output_layout_, event->suggested_output)) {
        wlr_cursor_map_input_to_output(cursor_, device, event->suggested_output);
    }
}

bool WlrServer::ExecuteWmShortcut(std::uint16_t wm_action, std::int32_t arg, bool &needs_arrange)
{
    if (!compositor_) {
        return false;
    }

    using Act = proto::shortcuts::WmActionKind;
    needs_arrange = true;
    switch (static_cast<Act>(wm_action)) {
    case Act::FocusLeft:
        if (!(focused_xdg_view_ && focused_xdg_view_->fullscreen)) {
            compositor_->MoveFocus(tree::Direction::Left);
        }
        return true;
    case Act::FocusRight:
        if (!(focused_xdg_view_ && focused_xdg_view_->fullscreen)) {
            compositor_->MoveFocus(tree::Direction::Right);
        }
        return true;
    case Act::FocusUp:
        if (!(focused_xdg_view_ && focused_xdg_view_->fullscreen)) {
            compositor_->MoveFocus(tree::Direction::Up);
        }
        return true;
    case Act::FocusDown:
        if (!(focused_xdg_view_ && focused_xdg_view_->fullscreen)) {
            compositor_->MoveFocus(tree::Direction::Down);
        }
        return true;
    case Act::SwapLeft:
        compositor_->SwapFocusDirection(tree::Direction::Left);
        return true;
    case Act::SwapRight:
        compositor_->SwapFocusDirection(tree::Direction::Right);
        return true;
    case Act::SwapUp:
        compositor_->SwapFocusDirection(tree::Direction::Up);
        return true;
    case Act::SwapDown:
        compositor_->SwapFocusDirection(tree::Direction::Down);
        return true;
    case Act::SwitchWorkspacePrev:
        needs_arrange = compositor_->SwitchWorkspaceRelative(-1, false);
        return true;
    case Act::SwitchWorkspaceNext:
        needs_arrange = compositor_->SwitchWorkspaceRelative(1, false);
        return true;
    case Act::SwitchWorkspaceIndex:
        if (arg >= 1) {
            needs_arrange = compositor_->SwitchWorkspace(std::to_string(arg));
        }
        return true;
    case Act::MoveWindowWorkspaceIndex:
        if (arg >= 1) {
            compositor_->GetTreeEngine().MoveWindowToWorkspace(
                compositor_->GetTreeEngine().GetFocusedWindow(), std::to_string(arg));
            compositor_->SynchronizeFocus();
        }
        return true;
    case Act::CreateWorkspace:
        needs_arrange = !compositor_->CreateNewWorkspace().empty();
        return true;
    case Act::ToggleOverview:
        ToggleOverview();
        needs_arrange = false;
        return true;
    case Act::ExitOverview:
        SetOverview(false);
        needs_arrange = false;
        return true;
    case Act::LayoutSplitV:
        compositor_->SetTreeLayout(tree::LayoutMode::SplitVertical);
        return true;
    case Act::LayoutSplitH:
        compositor_->SetTreeLayout(tree::LayoutMode::SplitHorizontal);
        return true;
    case Act::ToggleFullscreen:
        if (focused_xdg_view_) {
            SetXdgFullscreen(focused_xdg_view_, !focused_xdg_view_->fullscreen);
        }
        return true;
    case Act::RestoreDesktopGroup:
        RestoreDesktopGroup();
        return true;
    case Act::CloseFocused:
        CloseFocusedXdgView();
        return true;
    case Act::None:
        break;
    }
    needs_arrange = false;
    return false;
}

void WlrServer::HandleKeyboardKey(WlrKeyboardBinding *binding, void *data)
{
    if (!binding->keyboard->keymap || !binding->keyboard->xkb_state) {
        return;
    }

    auto *event = static_cast<wlr_keyboard_key_event *>(data);
    wlr_seat_set_keyboard(seat_, binding->keyboard);
    bool handled = false;
    if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED &&
        event->keycode < binding->consumed_keys.size()) {
        handled = binding->consumed_keys[event->keycode];
        binding->consumed_keys[event->keycode] = false;
    }

    auto *focused_kbd = XdgOwner(seat_->keyboard_state.focused_surface);
    const bool modal_focused = focused_kbd && focused_kbd->dialog && focused_kbd->modal &&
                               focused_kbd->mapped && focused_kbd->visible &&
                               !focused_kbd->dialog_orphaned;
    auto *focused_layer = (!focused_kbd && seat_->keyboard_state.focused_surface)
                              ? FindLayerSurface(seat_->keyboard_state.focused_surface)
                              : nullptr;
    const bool layer_text_focused = focused_layer && focused_layer->mapped &&
                                    focused_layer->visible && focused_layer->layer_surface &&
                                    focused_layer->layer_surface->current.keyboard_interactive ==
                                        ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND;

    if (!handled && shortcuts_) {
        const auto mods = wlr_keyboard_get_modifiers(binding->keyboard);
        const bool suppress_overview_shortcuts =
            modal_focused || (layer_text_focused && mods == 0U && event->keycode != KEY_ESC);
        const auto context = (overview_active_ && !suppress_overview_shortcuts)
                                 ? proto::shortcuts::ShortcutContext::Overview
                                 : proto::shortcuts::ShortcutContext::Global;
        const auto trigger = (event->state == WL_KEYBOARD_KEY_STATE_PRESSED)
                                 ? proto::shortcuts::TriggerMode::OnPress
                                 : proto::shortcuts::TriggerMode::OnRelease;

        const xkb_keysym_t *symbols{};
        const auto layout =
            xkb_state_key_get_layout(binding->keyboard->xkb_state, event->keycode + 8);
        const int count = xkb_keymap_key_get_syms_by_level(binding->keyboard->keymap,
                                                           event->keycode + 8, layout, 0, &symbols);

        bool needs_arrange = false;
        for (int i = 0; i < count && !handled; ++i) {
            auto hit = shortcuts_->Match(context, mods, symbols[i], trigger);
            if (!hit && trigger == proto::shortcuts::TriggerMode::OnPress) {
                hit = shortcuts_->Match(context, mods, symbols[i],
                                        proto::shortcuts::TriggerMode::OnRepeat);
            }
            if (!hit) {
                continue;
            }
            if (hit->route_kind == proto::shortcuts::RouteKind::CompositorLocal) {
                handled = ExecuteWmShortcut(static_cast<std::uint16_t>(hit->wm_action), hit->wm_arg,
                                            needs_arrange);
            } else {
                shortcuts_->ReportTriggered(hit->binding_id, event->time_msec,
                                            core::CurrentTimeNs());
                handled = true;
            }
        }

        if (handled) {
            if (event->state == WL_KEYBOARD_KEY_STATE_PRESSED &&
                event->keycode < binding->consumed_keys.size()) {
                binding->consumed_keys[event->keycode] = true;
            }
            if (needs_arrange) {
                if (overview_exiting_) {
                    overview_exiting_ = false;
                    ClearOverviewGeometries();
                }
                ArrangeXdgViews();
                SynchronizeXdgFocus();
            }
        }
    }
    auto *focused = XdgOwner(seat_->keyboard_state.focused_surface);
    const bool modal_escape = event->keycode == KEY_ESC && focused && focused->modal &&
                              focused->mapped && focused->visible && !focused->dialog_orphaned;
    if (!handled && (DialogInputAllowed(focused) || modal_escape)) {
        wlr_seat_keyboard_notify_key(seat_, event->time_msec, event->keycode, event->state);
    } else if (!handled && event->state == WL_KEYBOARD_KEY_STATE_PRESSED &&
               event->keycode < binding->consumed_keys.size()) {
        binding->consumed_keys[event->keycode] = true;
    }
}

void WlrServer::HandleKeyboardModifiers(WlrKeyboardBinding *binding)
{
    if (!binding->keyboard->keymap) {
        return;
    }

    wlr_seat_set_keyboard(seat_, binding->keyboard);
    auto *focused_surface = seat_->keyboard_state.focused_surface;
    auto *focused = XdgOwner(focused_surface);
    const bool xdg_ok = focused && focused->mapped && focused->visible && !focused->dialog_orphaned;
    const auto *focused_popup = !focused ? FindXdgPopup(focused_surface) : nullptr;
    const bool layer_ok = !focused && focused_surface &&
                          (FindLayerSurface(focused_surface) != nullptr ||
                           (focused_popup && focused_popup->layer_owner != nullptr));
    if (xdg_ok || layer_ok) {
        // Modifier state must follow releases while window motion gates keys,
        // otherwise the first admitted key can inherit a stale Shift/Ctrl mask.
        wlr_seat_keyboard_notify_modifiers(seat_, &binding->keyboard->modifiers);
    }
}

void WlrServer::HandleKeyboardKeymap(WlrKeyboardBinding *binding)
{
    if (!binding->keyboard->keymap) {
        return;
    }

    wlr_seat_set_keyboard(seat_, binding->keyboard);
    if (focused_xdg_view_) {
        FocusXdgView(focused_xdg_view_);
    }
}

void WlrServer::HandleKeyboardDestroy(WlrKeyboardBinding *binding)
{
    const bool active = wlr_seat_get_keyboard(seat_) == binding->keyboard;
    auto it = std::find_if(keyboards_.begin(), keyboards_.end(),
                           [binding](const auto &item) { return item.get() == binding; });
    if (it != keyboards_.end()) {
        keyboards_.erase(it);
    }
    if (active) {
        auto *replacement = static_cast<wlr_keyboard *>(nullptr);
        for (auto candidate = keyboards_.rbegin(); candidate != keyboards_.rend(); ++candidate) {
            if ((*candidate)->keyboard->keymap) {
                replacement = (*candidate)->keyboard;
                break;
            }
        }
        wlr_seat_set_keyboard(seat_, replacement);
        if (replacement && focused_xdg_view_) {
            FocusXdgView(focused_xdg_view_);
        }
    }
}

void WlrServer::CloseFocusedXdgView()
{
    if (focused_xdg_view_ && focused_xdg_view_->toplevel) {
        wlr_xdg_toplevel_send_close(focused_xdg_view_->toplevel);
    }
}

void WlrServer::HandleCursorMotion(uint32_t time_msec, double dx, double dy,
                                   wlr_input_device *device)
{
    ++pointer_events_;
    const auto age = static_cast<std::uint32_t>(core::CurrentTimeNs() / 1000000ULL) - time_msec;
    if (age < 60000) {
        pointer_event_age_.Record(age);
    }
    moving_cursor_ = true;
    wlr_cursor_move(cursor_, device, dx, dy);
    moving_cursor_ = false;
    UpdateGroupRecovery();
    UpdateFullscreenEdgeReveal(cursor_->x, cursor_->y);
    if (window_decorations_ && window_decorations_->IsDragging()) {
        window_decorations_->UpdateDragMotion(cursor_->x, cursor_->y, theme_snapshot_.get());
        return;
    }
    UpdateXdgPointerFocus(time_msec);
    if (compositor_) {
        compositor_->OnPointerMotion(static_cast<float>(cursor_->x), static_cast<float>(cursor_->y),
                                     static_cast<float>(dx), static_cast<float>(dy));
    }
    if (drag_manager_ && drag_manager_->IsDragging() && compositor_) {
        drag_manager_->UpdateDrag(static_cast<float>(cursor_->x), static_cast<float>(cursor_->y),
                                  compositor_->GetWindows());
    }
    // wlroots handles hardware cursor plane updates and software cursor damage.
    // Client hover changes submit their own damage; ordinary motion does not
    // force every output to redraw or reset an unchanged cursor image.
}

void WlrServer::HandleCursorMotionAbsolute(uint32_t time_msec, double x, double y,
                                           wlr_input_device *device)
{
    ++pointer_events_;
    const auto age = static_cast<std::uint32_t>(core::CurrentTimeNs() / 1000000ULL) - time_msec;
    if (age < 60000) {
        pointer_event_age_.Record(age);
    }
    moving_cursor_ = true;
    wlr_cursor_warp_absolute(cursor_, device, x, y);
    moving_cursor_ = false;
    UpdateGroupRecovery();
    UpdateFullscreenEdgeReveal(cursor_->x, cursor_->y);
    if (window_decorations_ && window_decorations_->IsDragging()) {
        window_decorations_->UpdateDragMotion(cursor_->x, cursor_->y, theme_snapshot_.get());
        return;
    }
    UpdateXdgPointerFocus(time_msec);
    if (compositor_) {
        compositor_->OnPointerMotion(static_cast<float>(cursor_->x),
                                     static_cast<float>(cursor_->y));
    }
    if (drag_manager_ && drag_manager_->IsDragging() && compositor_) {
        drag_manager_->UpdateDrag(static_cast<float>(cursor_->x), static_cast<float>(cursor_->y),
                                  compositor_->GetWindows());
    }
}

void WlrServer::HandleCursorButton(uint32_t time_msec, uint32_t button, uint32_t state,
                                   wlr_input_device *device)
{
    if (ConsumeGroupPointer(button, state, device)) {
        return;
    }
    if (HandleOverviewPointerButton(cursor_->x, cursor_->y, button, state)) {
        recovery_buttons_.insert({device, button});
        return;
    }
    if (window_decorations_ && window_decorations_->IsDragging() && state == WLR_BUTTON_RELEASED) {
        if (window_decorations_->HandlePointerRelease(button)) {
            UpdateXdgPointerFocus(time_msec);
            return;
        }
    }
    UpdateGroupRecovery();
    auto *hit = UpdateXdgPointerFocus(time_msec);
    if (state == WLR_BUTTON_PRESSED && !seat_->pointer_state.button_count &&
        !wlr_seat_pointer_has_grab(seat_)) {
        auto *deco_owner =
            (!hit && window_decorations_ && seat_->pointer_state.focused_surface)
                ? window_decorations_->OwnerViewForSurface(seat_->pointer_state.focused_surface)
                : nullptr;
        auto *modal_check_owner = hit ? hit : deco_owner;
        auto *modal = modal_check_owner ? ActiveModalDialog(modal_check_owner) : nullptr;
        if (modal && modal->visible) {
            // The parent's controls stay blocked, but its modal owns activation.
            // Keep the entire chord system-owned so its Up cannot leak elsewhere.
            FocusXdgView(modal);
            recovery_buttons_.insert({device, button});
            layout_controls_.CancelInput(contracts::LayoutInputKind::Pointer, 0);
            return;
        }
    }

    if (state == WLR_BUTTON_PRESSED) {
        auto *clicked_surface = seat_->pointer_state.focused_surface;
        auto *owner = clicked_surface ? XdgOwner(clicked_surface) : nullptr;
        auto *deco_owner = (!owner && clicked_surface && window_decorations_)
                               ? window_decorations_->OwnerViewForSurface(clicked_surface)
                               : nullptr;
        auto *layer = (!owner && !deco_owner && clicked_surface) ? FindLayerSurface(clicked_surface)
                                                                 : nullptr;
        auto *popup = clicked_surface ? FindXdgPopup(clicked_surface) : nullptr;
        wlr_surface *owner_surface = popup                           ? popup->OwnerSurface()
                                     : layer && layer->layer_surface ? layer->layer_surface->surface
                                     : owner && owner->toplevel && owner->toplevel->base
                                         ? owner->toplevel->base->surface
                                         : nullptr;
        DismissOtherPopups(owner_surface);
        if (layout_popover_.open && !deco_owner &&
            (!layer || layer->current_layer != ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY)) {
            DismissLayoutPopover();
        }
        if (owner) {
            FocusXdgView(owner);
        } else if (deco_owner) {
            FocusXdgView(deco_owner);
        } else if (layer && layer->layer_surface &&
                   layer->layer_surface->current.keyboard_interactive ==
                       ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND) {
            if (auto *keyboard = wlr_seat_get_keyboard(seat_);
                keyboard && !wlr_seat_keyboard_has_grab(seat_)) {
                wlr_seat_keyboard_notify_enter(seat_, layer->layer_surface->surface,
                                               keyboard->keycodes, keyboard->num_keycodes,
                                               &keyboard->modifiers);
            }
        }
    }
    auto *surface = seat_->pointer_state.focused_surface;
    const auto serial = wlr_seat_pointer_notify_button(seat_, time_msec, button,
                                                       static_cast<wl_pointer_button_state>(state));
    if (button == 272) {
        if (state == WLR_BUTTON_PRESSED) {
            control_pointer_device_ = device;
            RecordLayoutInput(surface, {contracts::LayoutInputKind::Pointer, serial, 0});
        } else {
            layout_controls_.ReleaseInput(contracts::LayoutInputKind::Pointer, 0,
                                          launch::MonotonicNs());
        }
    }
    wlr_seat_pointer_notify_frame(seat_);
    if (state == WLR_BUTTON_RELEASED && !seat_->pointer_state.button_count) {
        UpdateXdgPointerFocus(time_msec);
    }
    if (compositor_) {
        compositor_->OnPointerButton(button, state == WLR_BUTTON_PRESSED);
    }

    // Tiling Window Header & Drag-to-Split interaction (Left Click: 1 or 272)
    if (button == 1 || button == 272) {
        if (state == WLR_BUTTON_PRESSED) {
            if (compositor_) {
                const auto &windows = compositor_->GetWindows();
                for (size_t i = 0; i < windows.size(); ++i) {
                    auto &win = windows[i];
                    if (win->IsNative()) {
                        continue;
                    }
                    auto b = win->GetBounds();
                    if (cursor_->x >= b.x && cursor_->x <= b.x + b.width && cursor_->y >= b.y &&
                        cursor_->y <= b.y + b.height) {

                        compositor_->SetFocusedWindowIndex(static_cast<int>(i));

                        if (auto *dec = win->GetDecorator()) {
                            float lx = static_cast<float>(cursor_->x - b.x);
                            float ly = static_cast<float>(cursor_->y - b.y);
                            auto action = dec->HitTestHeader(lx, ly);
                            if (action == decoration::HeaderAction::TitlebarDrag) {
                                if (drag_manager_) {
                                    drag_manager_->BeginDrag(win, static_cast<float>(cursor_->x),
                                                             static_cast<float>(cursor_->y));
                                }
                            } else if (action == decoration::HeaderAction::Close) {
                                PRISM_LOG_INFO("WM-CHROME", "Clicked Close on tile '%s'",
                                               win->GetTitle().c_str());
                            } else if (action == decoration::HeaderAction::ToggleSplit) {
                                PRISM_LOG_INFO("WM-CHROME", "Clicked ToggleSplit on tile '%s'",
                                               win->GetTitle().c_str());
                            } else if (action == decoration::HeaderAction::ToggleFold) {
                                dec->ToggleFold();
                                PRISM_LOG_INFO("WM-CHROME",
                                               "Clicked ToggleFold on tile '%s' (folded=%d)",
                                               win->GetTitle().c_str(), dec->IsFolded());
                            } else if (action == decoration::HeaderAction::ToggleMonocle) {
                                core::Rect screen{0.0f, 30.0f, 1920.0f, 1050.0f};
                                if (!outputs_.empty() && outputs_[0]->wlr_output) {
                                    screen = core::Rect{
                                        0.0f, 30.0f,
                                        static_cast<float>(outputs_[0]->wlr_output->width),
                                        static_cast<float>(outputs_[0]->wlr_output->height - 30)};
                                }
                                dec->ToggleFullscreen(screen);
                                PRISM_LOG_INFO("WM-CHROME",
                                               "Clicked ToggleMonocle on tile '%s' (fullscreen=%d)",
                                               win->GetTitle().c_str(), dec->IsFullscreen());
                            }
                        }
                        break;
                    }
                }
            }
        } else {
            if (drag_manager_ && drag_manager_->IsDragging()) {
                auto res = drag_manager_->EndDrag();
                if (res.executed && res.source_window && res.target_window &&
                    res.source_window != res.target_window && compositor_) {
                    if (res.quadrant == decoration::DropQuadrant::Swap) {
                        auto src_node =
                            compositor_->GetTreeEngine().FindViewForWindow(res.source_window);
                        auto tgt_node =
                            compositor_->GetTreeEngine().FindViewForWindow(res.target_window);
                        if (src_node && tgt_node) {
                            compositor_->GetTreeEngine().SwapNodes(src_node, tgt_node);
                        }
                    } else {
                        tree::Direction dir = tree::Direction::Right;
                        if (res.quadrant == decoration::DropQuadrant::LeftSplit) {
                            dir = tree::Direction::Left;
                        } else if (res.quadrant == decoration::DropQuadrant::RightSplit) {
                            dir = tree::Direction::Right;
                        } else if (res.quadrant == decoration::DropQuadrant::TopSplit) {
                            dir = tree::Direction::Up;
                        } else if (res.quadrant == decoration::DropQuadrant::BottomSplit) {
                            dir = tree::Direction::Down;
                        }

                        auto tgt_node =
                            compositor_->GetTreeEngine().FindViewForWindow(res.target_window);
                        compositor_->GetTreeEngine().RemoveWindow(res.source_window);
                        compositor_->GetTreeEngine().InsertWindow(res.source_window, dir, tgt_node);
                    }
                    PRISM_LOG_INFO("WM-TILING", "Committed Drag-to-Split between [%s] and [%s]",
                                   res.source_window->GetTitle().c_str(),
                                   res.target_window->GetTitle().c_str());
                }
            }
        }
    }

    // Focus/topology changes and client reactions carry their own frame demand.
}

void WlrServer::HandleCursorAxis(uint32_t time_msec, int axis, double value, int32_t discrete,
                                 int source, int relative_direction)
{
    if (!recovery_buttons_.empty() ||
        !DialogInputAllowed(XdgOwner(seat_->pointer_state.focused_surface))) {
        return;
    }
    wlr_seat_pointer_notify_axis(
        seat_, time_msec, static_cast<wl_pointer_axis>(axis), value, discrete,
        static_cast<wl_pointer_axis_source>(source),
        static_cast<wl_pointer_axis_relative_direction>(relative_direction));
    wlr_seat_pointer_notify_frame(seat_);
}

WlrXdgView *WlrServer::UpdateXdgPointerFocus(uint32_t time_msec)
{
    if (arranging_group_transition_ || !windows_tree_ || !seat_ || !cursor_) {
        return nullptr;
    }
    if (!recovery_buttons_.empty()) {
        wlr_seat_pointer_notify_clear_focus(seat_);
        return nullptr;
    }
    double sx = 0.0;
    double sy = 0.0;
    if (seat_->pointer_state.button_count && !wlr_seat_pointer_has_grab(seat_)) {
        // The default seat grab does not keep compositor hit testing on the
        // Down surface. Preserve this sequence across gaps and other windows.
        auto *focused = seat_->pointer_state.focused_surface;
        auto *owner = XdgOwner(focused);
        if (!DialogInputAllowed(owner)) {
            wlr_seat_pointer_notify_clear_focus(seat_);
            return owner;
        }
        auto *group_motion = group_geometry_ ? group_geometry_->ForSurface(focused) : nullptr;
        auto *surface_motion = FindSurfaceGeometryForSurface(focused);
        auto *motion = surface_motion ? surface_motion : group_motion;
        if (motion ? motion->Position(focused, cursor_->x, cursor_->y, sx, sy)
                   : SurfacePosition(scene_, focused, cursor_->x, cursor_->y, sx, sy)) {
            wlr_seat_pointer_notify_motion(seat_, time_msec, sx, sy);
        } else {
            wlr_seat_pointer_notify_clear_focus(seat_);
        }
        wlr_seat_pointer_notify_frame(seat_);
        return owner;
    }
    struct wlr_surface *surface = nullptr;
    for (auto *tree :
         {overlay_tree_, chrome_tree_, windows_tree_, bottom_tree_, background_tree_}) {
        if (!tree) {
            continue;
        }
        wlr_scene_node *node{};
        if (tree == windows_tree_ && (HasSurfaceGeometries() || group_geometry_)) {
            wlr_scene_node *child;
            wl_list_for_each_reverse(child, &tree->children, link)
            {
                auto *motion = group_geometry_ ? group_geometry_->ForNode(child) : nullptr;
                if (auto *surface_motion = FindSurfaceGeometryForNode(child)) {
                    motion = surface_motion;
                }
                if (motion) {
                    surface = motion->Hit(cursor_->x, cursor_->y, sx, sy);
                    if (surface) {
                        break;
                    }
                } else {
                    node = wlr_scene_node_at(child, cursor_->x, cursor_->y, &sx, &sy);
                    if (node) {
                        break;
                    }
                }
            }
        } else {
            node = wlr_scene_node_at(&tree->node, cursor_->x, cursor_->y, &sx, &sy);
        }
        if (node && node->type == WLR_SCENE_NODE_BUFFER) {
            auto *scene_surface =
                wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
            if (scene_surface &&
                ConstrainRecoveryFocus(scene_surface->surface, cursor_->x, cursor_->y)) {
                surface = scene_surface->surface;
            }
        }
        if (surface) {
            break;
        }
    }
    auto *owner = XdgOwner(surface);
    auto *deco_owner = (!owner && surface && window_decorations_)
                           ? window_decorations_->OwnerViewForSurface(surface)
                           : nullptr;
    if (surface && !DialogInputAllowed(owner ? owner : deco_owner)) {
        surface = nullptr;
    }
    if (surface) {
        wlr_seat_pointer_notify_enter(seat_, surface, sx, sy);
        wlr_seat_pointer_notify_motion(seat_, time_msec, sx, sy);
    } else {
        wlr_seat_pointer_notify_clear_focus(seat_);
    }
    wlr_seat_pointer_notify_frame(seat_);
    return owner;
}

} // namespace prism::wm
