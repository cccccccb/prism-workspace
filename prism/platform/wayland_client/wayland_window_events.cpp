#include "presentation-time-client-protocol.h"
#include "prism-surface-anchors-v1-client.h"
#include "prism-surface-effects-client.h"
#include "prism-window-decoration-v1-client.h"
#include "wayland_window_p.hpp"
#include "wlr-layer-shell-unstable-v1-client.h"
#include "xdg-dialog-v1-client.h"
#include "xdg-foreign-unstable-v2-client.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

namespace prism::platform {
std::uint64_t WaylandWindow::InputTimeNs()
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch())
                                          .count());
}

contracts::InputSource WaylandWindow::PointerSource() const
{
    return {seat_identity_, 1, pointer_generation_};
}

contracts::InputSource WaylandWindow::KeyboardSource() const
{
    return {seat_identity_, 2, keyboard_generation_};
}

void WaylandWindow::ReleasePointer()
{
    if (!pointer_) {
        return;
    }

    const auto source = PointerSource();
    wl_pointer_release(pointer_);
    pointer_ = nullptr;
    auto *focus = pointer_focus_surface_;
    pointer_focus_surface_ = nullptr;
    pointer_position_ = {};

    const contracts::PointerCancelEvent event{contracts::WindowId{1}, InputTimeNs(), source};
    if (FindPopup(focus) || FindDialog(focus) || FindDecoration(focus)) {
        EmitSurfaceInput(focus, event);
    } else {
        Emit(event);
    }
}

void WaylandWindow::RegistryGlobal(void *data, wl_registry *registry, std::uint32_t name,
                                   const char *interface, std::uint32_t version)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
        self.compositor_ = static_cast<wl_compositor *>(
            wl_registry_bind(registry, name, &wl_compositor_interface, std::min(version, 4u)));
    } else if (std::strcmp(interface, wp_presentation_interface.name) == 0) {
        self.presentation_ = static_cast<wp_presentation *>(
            wl_registry_bind(registry, name, &wp_presentation_interface, 1));
        static const wp_presentation_listener listener{.clock_id = PresentationClock};
        wp_presentation_add_listener(self.presentation_, &listener, &self);
    } else if (std::strcmp(interface, prism_surface_effect_manager_v1_interface.name) == 0) {
        self.effect_manager_ = static_cast<prism_surface_effect_manager_v1 *>(wl_registry_bind(
            registry, name, &prism_surface_effect_manager_v1_interface, std::min(version, 3u)));
        static const prism_surface_effect_manager_v1_listener listener{
            .capabilities = EffectCapabilities,
            .contour_capabilities = ContourCapabilities,
            .popup_backdrop_capabilities = PopupBackdropCapabilities};
        prism_surface_effect_manager_v1_add_listener(self.effect_manager_, &listener, &self);
    } else if (std::strcmp(interface, prism_surface_anchor_manager_v1_interface.name) == 0) {
        self.anchor_manager_ = static_cast<prism_surface_anchor_manager_v1 *>(
            wl_registry_bind(registry, name, &prism_surface_anchor_manager_v1_interface, 1u));
    } else if (std::strcmp(interface, prism_window_decoration_manager_v1_interface.name) == 0) {
        self.decoration_manager_ = static_cast<prism_window_decoration_manager_v1 *>(
            wl_registry_bind(registry, name, &prism_window_decoration_manager_v1_interface, 1u));
    } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
        self.shm_ = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (std::strcmp(interface, xdg_wm_base_interface.name) == 0) {
        self.shell_ =
            static_cast<xdg_wm_base *>(wl_registry_bind(registry, name, &xdg_wm_base_interface, 1));
        static const xdg_wm_base_listener listener{.ping = ShellPing};
        xdg_wm_base_add_listener(self.shell_, &listener, &self);
    } else if (std::strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
        self.layer_shell_ = static_cast<zwlr_layer_shell_v1 *>(wl_registry_bind(
            registry, name, &zwlr_layer_shell_v1_interface, std::min(version, 4u)));
    } else if (std::strcmp(interface, xdg_wm_dialog_v1_interface.name) == 0) {
        self.dialog_manager_ = static_cast<xdg_wm_dialog_v1 *>(
            wl_registry_bind(registry, name, &xdg_wm_dialog_v1_interface, 1));
    } else if (std::strcmp(interface, zxdg_exporter_v2_interface.name) == 0) {
        self.foreign_exporter_ = static_cast<zxdg_exporter_v2 *>(
            wl_registry_bind(registry, name, &zxdg_exporter_v2_interface, 1));
    } else if (std::strcmp(interface, zxdg_importer_v2_interface.name) == 0) {
        self.foreign_importer_ = static_cast<zxdg_importer_v2 *>(
            wl_registry_bind(registry, name, &zxdg_importer_v2_interface, 1));
    } else if (std::strcmp(interface, wl_seat_interface.name) == 0) {
        if (self.seat_) {
            return; // One seat for the first client iteration.
        }
        self.seat_ = static_cast<wl_seat *>(
            wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, 5u)));
        self.seat_global_name_ = name;
        ++self.seat_identity_;
        static const wl_seat_listener listener{.capabilities = SeatCapabilities, .name = SeatName};
        wl_seat_add_listener(self.seat_, &listener, &self);
    }
}

void WaylandWindow::EffectCapabilities(void *data, prism_surface_effect_manager_v1 *,
                                       std::uint32_t supported)
{
    static_cast<WaylandWindow *>(data)->backdrop_supported_ = supported != 0;
}

void WaylandWindow::ContourCapabilities(void *data, prism_surface_effect_manager_v1 *,
                                        std::uint32_t supported)
{
    static_cast<WaylandWindow *>(data)->contour_supported_ = supported != 0;
}

void WaylandWindow::PopupBackdropCapabilities(void *data, prism_surface_effect_manager_v1 *,
                                              std::uint32_t supported)
{
    static_cast<WaylandWindow *>(data)->popup_backdrop_supported_ = supported != 0;
}

void WaylandWindow::RegistryGlobalRemove(void *data, wl_registry *, std::uint32_t name)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (name != self.seat_global_name_) {
        return;
    }
    self.ReleasePointer();
    self.ReleaseKeyboard();
    self.ReleaseTouch();
    if (self.seat_) {
        wl_seat_release(self.seat_);
    }
    self.pointer_ = nullptr;
    self.keyboard_ = nullptr;
    self.seat_ = nullptr;
    self.seat_global_name_ = 0;
}

void WaylandWindow::ShellPing(void *, xdg_wm_base *shell, std::uint32_t serial)
{
    xdg_wm_base_pong(shell, serial);
}

void WaylandWindow::ApplyConfigure(int width, int height)
{
    const int safe_width = std::clamp(width, 1, 4096);
    const int safe_height = std::clamp(height, 1, 4096);
    const bool resize = !mapped_ ||
                        metrics_.buffer_size.width != static_cast<std::uint32_t>(safe_width) ||
                        metrics_.buffer_size.height != static_cast<std::uint32_t>(safe_height);
    metrics_ = {{static_cast<double>(safe_width), static_cast<double>(safe_height)},
                {static_cast<std::uint32_t>(safe_width), static_cast<std::uint32_t>(safe_height)},
                1.0};
    if (mapped_ && metrics_.logical_size != committed_logical_size_) {
        ClosePopups();
    }
    if (deferred_close_) {
        return;
    }
    configured_ = true;
    ++configure_count_;
    update_requested_ = true;
    state_pending_ = true; // The configure acknowledgement requires a commit.
    force_pixels_ |= resize;
    if (resize) {
        input_sent_ = false;
    }
    Emit(contracts::ConfigureEvent{contracts::WindowId{1}, metrics_, configure_count_});
    if (resize && frame_callback_) {
        wl_callback_destroy(frame_callback_);
        frame_callback_ = nullptr;
    }
    TrySubmit();
}

void WaylandWindow::SurfaceConfigure(void *data, xdg_surface *surface, std::uint32_t serial)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    xdg_surface_ack_configure(surface, serial);
    const int width = self.pending_width_ > 0
                          ? self.pending_width_
                          : (self.configured_ ? static_cast<int>(self.metrics_.logical_size.width)
                                              : self.preferred_width_);
    const int height = self.pending_height_ > 0
                           ? self.pending_height_
                           : (self.configured_ ? static_cast<int>(self.metrics_.logical_size.height)
                                               : self.preferred_height_);
    self.ApplyConfigure(width, height);
}

void WaylandWindow::LayerConfigure(void *data, zwlr_layer_surface_v1 *surface, std::uint32_t serial,
                                   std::uint32_t width, std::uint32_t height)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    zwlr_layer_surface_v1_ack_configure(surface, serial);
    const int resolved_w =
        width > 0 ? static_cast<int>(width)
                  : (self.configured_ ? static_cast<int>(self.metrics_.logical_size.width)
                                      : self.preferred_width_);
    const int resolved_h =
        height > 0 ? static_cast<int>(height)
                   : (self.configured_ ? static_cast<int>(self.metrics_.logical_size.height)
                                       : self.preferred_height_);
    self.ApplyConfigure(resolved_w, resolved_h);
}

void WaylandWindow::LayerClosed(void *data, zwlr_layer_surface_v1 *)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    self.close_requested_ = !self.defer_close_requests_;
    self.Emit(contracts::CloseRequestedEvent{contracts::WindowId{1}});
}

void WaylandWindow::ToplevelConfigure(void *data, xdg_toplevel *, std::int32_t width,
                                      std::int32_t height, wl_array *)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    self.pending_width_ = width;
    self.pending_height_ = height;
}

void WaylandWindow::ToplevelClose(void *data, xdg_toplevel *)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    self.close_requested_ = !self.defer_close_requests_;
    self.Emit(contracts::CloseRequestedEvent{contracts::WindowId{1}});
}

void WaylandWindow::ToplevelConfigureBounds(void *, xdg_toplevel *, std::int32_t, std::int32_t)
{
}

void WaylandWindow::ToplevelCapabilities(void *, xdg_toplevel *, wl_array *)
{
}

void WaylandWindow::ExportedToplevelHandle(void *data, zxdg_exported_v2 *, const char *handle)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (handle && *handle != '\0') {
        self.exported_handle_ = std::string("wayland:") + handle;
    }
}

void WaylandWindow::ImportedParentDestroyed(void *data, zxdg_imported_v2 *)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (!self.require_foreign_parent_) {
        return;
    }
    self.close_requested_ = !self.defer_close_requests_;
    self.Emit(contracts::CloseRequestedEvent{contracts::WindowId{1}});
}

void WaylandWindow::SeatCapabilities(void *data, wl_seat *seat, std::uint32_t caps)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !self.pointer_) {
        self.pointer_ = wl_seat_get_pointer(seat);
        ++self.pointer_generation_;
        static const wl_pointer_listener listener{.enter = PointerEnter,
                                                  .leave = PointerLeave,
                                                  .motion = PointerMotion,
                                                  .button = PointerButton,
                                                  .axis = PointerAxis,
                                                  .frame = PointerFrame,
                                                  .axis_source = PointerAxisSource,
                                                  .axis_stop = PointerAxisStop,
                                                  .axis_discrete = PointerAxisDiscrete,
                                                  .axis_value120 = PointerAxisValue120,
                                                  .axis_relative_direction =
                                                      PointerAxisRelativeDirection};
        wl_pointer_add_listener(self.pointer_, &listener, &self);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && self.pointer_) {
        self.ReleasePointer();
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !self.keyboard_) {
        self.keyboard_ = wl_seat_get_keyboard(seat);
        ++self.keyboard_generation_;
        static const wl_keyboard_listener listener{.keymap = KeyboardKeymap,
                                                   .enter = KeyboardEnter,
                                                   .leave = KeyboardLeave,
                                                   .key = KeyboardKey,
                                                   .modifiers = KeyboardModifiers,
                                                   .repeat_info = KeyboardRepeatInfo};
        wl_keyboard_add_listener(self.keyboard_, &listener, &self);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && self.keyboard_) {
        self.ReleaseKeyboard();
    }
    self.UpdateTouchCapability(seat, caps);
}

void WaylandWindow::SeatName(void *, wl_seat *, const char *)
{
}

void WaylandWindow::PointerEnter(void *data, wl_pointer *, std::uint32_t, wl_surface *surface,
                                 wl_fixed_t x, wl_fixed_t y)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    self.pointer_focus_surface_ = surface;
    if (surface == self.surface_) {
        ++self.pointer_enter_count_;
    }
    self.pointer_position_ = {wl_fixed_to_double(x), wl_fixed_to_double(y)};
    self.EmitSurfaceInput(
        surface, contracts::PointerEnterEvent{contracts::WindowId{1}, self.pointer_position_,
                                              InputTimeNs(), self.PointerSource()});
}

void WaylandWindow::PointerLeave(void *data, wl_pointer *, std::uint32_t, wl_surface *surface)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (self.pointer_focus_surface_ == surface) {
        self.pointer_focus_surface_ = nullptr;
    }
    self.EmitSurfaceInput(
        surface,
        contracts::PointerLeaveEvent{contracts::WindowId{1}, InputTimeNs(), self.PointerSource()});
}

void WaylandWindow::PointerMotion(void *data, wl_pointer *, std::uint32_t, wl_fixed_t x,
                                  wl_fixed_t y)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (!self.pointer_focus_surface_) {
        return;
    }
    self.pointer_position_ = {wl_fixed_to_double(x), wl_fixed_to_double(y)};
    self.EmitSurfaceInput(self.pointer_focus_surface_,
                          contracts::PointerMotionEvent{contracts::WindowId{1},
                                                        self.pointer_position_, InputTimeNs(),
                                                        self.PointerSource()});
}

void WaylandWindow::PointerButton(void *data, wl_pointer *, std::uint32_t serial, std::uint32_t,
                                  std::uint32_t button, std::uint32_t state)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (!self.pointer_focus_surface_) {
        return;
    }
    if (self.pointer_focus_surface_ == self.surface_) {
        ++self.pointer_button_count_;
    }
    contracts::PointerButton mapped = contracts::PointerButton::Other;
    if (button == BTN_LEFT) {
        mapped = contracts::PointerButton::Primary;
    } else if (button == BTN_RIGHT) {
        mapped = contracts::PointerButton::Secondary;
    } else if (button == BTN_MIDDLE) {
        mapped = contracts::PointerButton::Middle;
    } else if (button == BTN_SIDE) {
        mapped = contracts::PointerButton::Back;
    } else if (button == BTN_EXTRA) {
        mapped = contracts::PointerButton::Forward;
    }
    self.EmitSurfaceInput(
        self.pointer_focus_surface_,
        contracts::PointerButtonEvent{contracts::WindowId{1}, self.pointer_position_, mapped,
                                      state == WL_POINTER_BUTTON_STATE_PRESSED
                                          ? contracts::ButtonState::Pressed
                                          : contracts::ButtonState::Released,
                                      mapped == contracts::PointerButton::Other ? button : 0,
                                      InputTimeNs(), self.PointerSource(), serial});
}

void WaylandWindow::PointerAxis(void *data, wl_pointer *, std::uint32_t, std::uint32_t axis,
                                wl_fixed_t value)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    if (!self.pointer_focus_surface_) {
        return;
    }
    const double delta = wl_fixed_to_double(value);
    self.EmitSurfaceInput(
        self.pointer_focus_surface_,
        contracts::PointerScrollEvent{contracts::WindowId{1}, self.pointer_position_,
                                      axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL ? delta : 0.0,
                                      axis == WL_POINTER_AXIS_VERTICAL_SCROLL ? delta : 0.0,
                                      InputTimeNs(), self.PointerSource()});
}

void WaylandWindow::PointerFrame(void *, wl_pointer *)
{
}

void WaylandWindow::PointerAxisSource(void *, wl_pointer *, std::uint32_t)
{
}

void WaylandWindow::PointerAxisStop(void *, wl_pointer *, std::uint32_t, std::uint32_t)
{
}

void WaylandWindow::PointerAxisDiscrete(void *, wl_pointer *, std::uint32_t, std::int32_t)
{
}

void WaylandWindow::PointerAxisValue120(void *, wl_pointer *, std::uint32_t, std::int32_t)
{
}

void WaylandWindow::PointerAxisRelativeDirection(void *, wl_pointer *, std::uint32_t, std::uint32_t)
{
}

void WaylandWindow::FrameDone(void *data, wl_callback *callback, std::uint32_t)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    wl_callback_destroy(callback);
    if (self.frame_callback_ == callback) {
        self.frame_callback_ = nullptr;
        self.frame_callback_submission_ = {};
    }
    ++self.frame_done_count_;
    self.TrySubmit();
}

void WaylandWindow::BufferRelease(void *data, wl_buffer *)
{
    auto *buffer = static_cast<ShmBuffer *>(data);
    buffer->busy = false;
}

void WaylandWindow::PresentationClock(void *, wp_presentation *, std::uint32_t)
{
}

void WaylandWindow::PresentationOutput(void *, struct wp_presentation_feedback *, wl_output *)
{
}

void WaylandWindow::DeliverPresentation(PixelPresentation event)
{
    if (event.outcome == PresentationOutcome::Discarded) {
        if (frame_callback_ && frame_callback_submission_ == event.submission) {
            // The request has already been committed. Only this discarded
            // submission's callback may be retired, never a newer frame's.
            wl_callback_destroy(frame_callback_);
            frame_callback_ = nullptr;
            frame_callback_submission_ = {};
        }
        if (!presentation_count_ && event.submission == last_pixel_submission_) {
            update_requested_ = true;
            force_pixels_ = true;
        }
    }
    if (presentation_handler_) {
        presentation_handler_(event);
    }
}

void WaylandWindow::FinishPresentation(struct wp_presentation_feedback *feedback,
                                       PresentationOutcome outcome)
{
    for (auto &pending : feedbacks_) {
        if (pending.handle != feedback) {
            continue;
        }
        wp_presentation_feedback_destroy(feedback);
        pending.handle = nullptr;
        pending.completed = outcome;
        if (pending.committed) {
            const PixelPresentation event{pending.submission, outcome};
            pending = {};
            DeliverPresentation(event);
        }
        return;
    }
}

void WaylandWindow::DispatchCompletedPresentations()
{
    for (auto &pending : feedbacks_) {
        if (!pending.committed || !pending.completed) {
            continue;
        }
        const PixelPresentation event{pending.submission, *pending.completed};
        pending = {};
        DeliverPresentation(event);
    }
}

void WaylandWindow::PresentationDone(void *data, struct wp_presentation_feedback *feedback,
                                     std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                                     std::uint32_t, std::uint32_t, std::uint32_t)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    ++self.presentation_count_;
    self.FinishPresentation(feedback, PresentationOutcome::Presented);
}

void WaylandWindow::PresentationDiscarded(void *data, struct wp_presentation_feedback *feedback)
{
    auto &self = *static_cast<WaylandWindow *>(data);
    ++self.discarded_count_;
    self.FinishPresentation(feedback, PresentationOutcome::Discarded);
}

} // namespace prism::platform
