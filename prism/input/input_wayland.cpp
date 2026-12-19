#include "input_wayland_p.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <unistd.h>
#include <utility>

namespace prism::input {

namespace {

constexpr int kOpRoundtripTimeoutMs = 1200;

struct SyncState {
    bool done{false};
};

void SyncDoneCb(void *data, wl_callback *callback, std::uint32_t)
{
    auto *state = static_cast<SyncState *>(data);
    state->done = true;
    wl_callback_destroy(callback);
}

const wl_callback_listener kSyncListener = {
    SyncDoneCb,
};

int RemainingMs(InputClock::time_point deadline) noexcept
{
    const auto now = InputClock::now();
    if (now >= deadline) {
        return 0;
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::max<std::int64_t>(1, ms));
}

std::uint32_t MonotonicMs() noexcept
{
    return static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(InputClock::now().time_since_epoch())
            .count());
}

std::uint32_t LinuxButtonCode(PointerButton button) noexcept
{
    switch (button) {
    case PointerButton::Left:
        return BTN_LEFT;
    case PointerButton::Right:
        return BTN_RIGHT;
    case PointerButton::Middle:
        return BTN_MIDDLE;
    }
    return BTN_LEFT;
}

void RegistryGlobalCb(void *data, wl_registry *registry, std::uint32_t name, const char *interface,
                      std::uint32_t version)
{
    static_cast<WaylandInputDriver *>(data)->OnRegistryGlobal(registry, name, interface, version);
}

void RegistryRemoveCb(void *, wl_registry *, std::uint32_t)
{
}

const wl_registry_listener kRegistryListener = {
    RegistryGlobalCb,
    RegistryRemoveCb,
};

void OutputGeometryCb(void *, wl_output *, std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                      std::int32_t, const char *, const char *, std::int32_t)
{
}

void OutputModeCb(void *data, wl_output *, std::uint32_t flags, std::int32_t width,
                  std::int32_t height, std::int32_t)
{
    static_cast<WaylandInputDriver *>(data)->OnOutputMode(flags, width, height);
}

void OutputDoneCb(void *, wl_output *)
{
}

void OutputScaleCb(void *, wl_output *, std::int32_t)
{
}

void OutputNameCb(void *, wl_output *, const char *)
{
}

void OutputDescCb(void *, wl_output *, const char *)
{
}

const wl_output_listener kOutputListener = {
    OutputGeometryCb, OutputModeCb, OutputDoneCb, OutputScaleCb, OutputNameCb, OutputDescCb,
};

} // namespace

WaylandInputDriver::WaylandInputDriver(std::string wayland_display)
    : configured_display_(std::move(wayland_display))
{
}

WaylandInputDriver::~WaylandInputDriver()
{
    Disconnect();
}

std::string WaylandInputDriver::ResolveDisplayName() const
{
    if (!configured_display_.empty()) {
        return configured_display_;
    }
    if (const char *env = std::getenv("WAYLAND_DISPLAY"); env && env[0] != '\0') {
        return env;
    }
    return "wayland-prism-0";
}

bool WaylandInputDriver::FlushDisplayBounded(InputClock::time_point deadline,
                                             std::string *diagnostic)
{
    if (!display_) {
        return false;
    }

    while (wl_display_flush(display_) < 0) {
        if (errno != EAGAIN) {
            if (diagnostic) {
                *diagnostic = "wl_display_flush failed: " + std::string(std::strerror(errno));
            }
            return false;
        }
        const int rem = RemainingMs(deadline);
        if (rem <= 0) {
            if (diagnostic) {
                *diagnostic = "Timed out flushing Wayland display";
            }
            return false;
        }
        pollfd pfd{wl_display_get_fd(display_), POLLOUT, 0};
        const int rc = ::poll(&pfd, 1, rem);
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        if (rc <= 0) {
            if (diagnostic) {
                *diagnostic = "Timed out waiting for Wayland display writability";
            }
            return false;
        }
    }

    return true;
}

bool WaylandInputDriver::RoundtripBounded(InputClock::time_point deadline, std::string *diagnostic)
{
    if (!display_) {
        return false;
    }

    SyncState sync_state;
    wl_callback *cb = wl_display_sync(display_);
    if (!cb) {
        if (diagnostic) {
            *diagnostic = "wl_display_sync failed";
        }
        return false;
    }
    wl_callback_add_listener(cb, &kSyncListener, &sync_state);

    while (!sync_state.done) {
        if (wl_display_dispatch_pending(display_) < 0) {
            if (!sync_state.done) {
                wl_callback_destroy(cb);
            }
            if (diagnostic) {
                *diagnostic = "Wayland dispatch_pending failed";
            }
            return false;
        }
        if (sync_state.done) {
            break;
        }

        while (wl_display_prepare_read(display_) != 0) {
            if (wl_display_dispatch_pending(display_) < 0) {
                if (!sync_state.done) {
                    wl_callback_destroy(cb);
                }
                if (diagnostic) {
                    *diagnostic = "Wayland dispatch_pending failed during prepare_read";
                }
                return false;
            }
            if (sync_state.done) {
                return true;
            }
        }

        if (!FlushDisplayBounded(deadline, diagnostic)) {
            wl_display_cancel_read(display_);
            if (!sync_state.done) {
                wl_callback_destroy(cb);
            }
            return false;
        }

        const int rem = RemainingMs(deadline);
        if (rem <= 0) {
            wl_display_cancel_read(display_);
            if (!sync_state.done) {
                wl_callback_destroy(cb);
            }
            if (diagnostic) {
                *diagnostic = "Timed out waiting for Wayland compositor roundtrip";
            }
            return false;
        }

        pollfd pfd{wl_display_get_fd(display_), POLLIN, 0};
        const int rc = ::poll(&pfd, 1, rem);
        if (rc < 0) {
            wl_display_cancel_read(display_);
            if (errno == EINTR) {
                continue;
            }
            if (!sync_state.done) {
                wl_callback_destroy(cb);
            }
            if (diagnostic) {
                *diagnostic = "poll() failed on Wayland display fd";
            }
            return false;
        }
        if (rc == 0) {
            wl_display_cancel_read(display_);
            if (!sync_state.done) {
                wl_callback_destroy(cb);
            }
            if (diagnostic) {
                *diagnostic = "Timed out waiting for Wayland compositor roundtrip";
            }
            return false;
        }
        if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            wl_display_cancel_read(display_);
            if (!sync_state.done) {
                wl_callback_destroy(cb);
            }
            if (diagnostic) {
                *diagnostic = "Wayland compositor closed connection";
            }
            return false;
        }

        if (wl_display_read_events(display_) < 0 || wl_display_dispatch_pending(display_) < 0) {
            if (!sync_state.done) {
                wl_callback_destroy(cb);
            }
            if (diagnostic) {
                *diagnostic = "Failed reading Wayland events";
            }
            return false;
        }
    }

    return true;
}

void WaylandInputDriver::Disconnect() noexcept
{
    ClearActiveSends();
    ClearOwnSource();
    ClearSelectionOffer();
    for (auto &offer : pending_offers_) {
        if (offer && offer->proxy) {
            zwlr_data_control_offer_v1_destroy(offer->proxy);
        }
    }
    pending_offers_.clear();

    if (data_dev_) {
        zwlr_data_control_device_v1_destroy(data_dev_);
        data_dev_ = nullptr;
    }
    if (data_ctrl_mgr_) {
        zwlr_data_control_manager_v1_destroy(data_ctrl_mgr_);
        data_ctrl_mgr_ = nullptr;
    }
    if (vkbd_) {
        zwp_virtual_keyboard_v1_destroy(vkbd_);
        vkbd_ = nullptr;
    }
    if (vkbd_mgr_) {
        wl_proxy_destroy(reinterpret_cast<wl_proxy *>(vkbd_mgr_));
        vkbd_mgr_ = nullptr;
    }
    if (vptr_) {
        zwlr_virtual_pointer_v1_destroy(vptr_);
        vptr_ = nullptr;
    }
    if (vptr_mgr_) {
        zwlr_virtual_pointer_manager_v1_destroy(vptr_mgr_);
        vptr_mgr_ = nullptr;
    }
    if (output_) {
        wl_output_destroy(output_);
        output_ = nullptr;
    }
    if (seat_) {
        wl_seat_destroy(seat_);
        seat_ = nullptr;
    }
    if (registry_) {
        wl_registry_destroy(registry_);
        registry_ = nullptr;
    }
    if (display_) {
        wl_display_disconnect(display_);
        display_ = nullptr;
    }
    if (xkb_keymap_) {
        xkb_keymap_unref(xkb_keymap_);
        xkb_keymap_ = nullptr;
    }
    if (xkb_ctx_) {
        xkb_context_unref(xkb_ctx_);
        xkb_ctx_ = nullptr;
    }
}

void WaylandInputDriver::OnRegistryGlobal(wl_registry *registry, std::uint32_t name,
                                          const char *interface, std::uint32_t version)
{
    const std::string_view iface(interface);
    if (iface == wl_seat_interface.name && !seat_) {
        seat_ = static_cast<wl_seat *>(
            wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, 5U)));
    } else if (iface == wl_output_interface.name && !output_) {
        output_ = static_cast<wl_output *>(
            wl_registry_bind(registry, name, &wl_output_interface, std::min(version, 4U)));
        if (output_) {
            wl_output_add_listener(output_, &kOutputListener, this);
        }
    } else if (iface == zwp_virtual_keyboard_manager_v1_interface.name && !vkbd_mgr_) {
        vkbd_mgr_ = static_cast<zwp_virtual_keyboard_manager_v1 *>(
            wl_registry_bind(registry, name, &zwp_virtual_keyboard_manager_v1_interface, 1U));
    } else if (iface == zwlr_virtual_pointer_manager_v1_interface.name && !vptr_mgr_) {
        vptr_mgr_ = static_cast<zwlr_virtual_pointer_manager_v1 *>(wl_registry_bind(
            registry, name, &zwlr_virtual_pointer_manager_v1_interface, std::min(version, 2U)));
    } else if (iface == zwlr_data_control_manager_v1_interface.name && !data_ctrl_mgr_) {
        data_ctrl_mgr_ = static_cast<zwlr_data_control_manager_v1 *>(wl_registry_bind(
            registry, name, &zwlr_data_control_manager_v1_interface, std::min(version, 2U)));
    }
}

void WaylandInputDriver::OnOutputMode(std::uint32_t flags, std::int32_t width, std::int32_t height)
{
    if ((flags & WL_OUTPUT_MODE_CURRENT) != 0 && width > 0 && height > 0) {
        output_width_ = static_cast<std::uint32_t>(width);
        output_height_ = static_cast<std::uint32_t>(height);
    }
}

bool WaylandInputDriver::EnsureConnected(int timeout_ms, std::string *diagnostic)
{
    if (display_ && wl_display_get_error(display_) == 0) {
        return true;
    }

    Disconnect();

    const InputClock::time_point deadline =
        InputClock::now() + std::chrono::milliseconds(std::max(100, timeout_ms));
    const std::string target = ResolveDisplayName();
    display_ = wl_display_connect(target.c_str());
    if (!display_) {
        if (diagnostic) {
            *diagnostic = "Failed to connect to Wayland display '" + target + "'";
        }
        return false;
    }

    registry_ = wl_display_get_registry(display_);
    if (!registry_) {
        Disconnect();
        if (diagnostic) {
            *diagnostic = "Failed to obtain Wayland registry";
        }
        return false;
    }

    wl_registry_add_listener(registry_, &kRegistryListener, this);
    if (!RoundtripBounded(deadline, diagnostic) || !RoundtripBounded(deadline, diagnostic)) {
        Disconnect();
        return false;
    }

    if (!seat_) {
        Disconnect();
        if (diagnostic) {
            *diagnostic = "Compositor did not advertise wl_seat";
        }
        return false;
    }

    if (vkbd_mgr_) {
        vkbd_ = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(vkbd_mgr_, seat_);
        if (vkbd_ && !SetupKeymap(diagnostic)) {
            Disconnect();
            return false;
        }
    }

    if (vptr_mgr_) {
        vptr_ = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(vptr_mgr_, seat_);
    }

    AttachDataDevice();

    if (!RoundtripBounded(deadline, diagnostic)) {
        Disconnect();
        return false;
    }

    return true;
}

int WaylandInputDriver::DisplayFd() const noexcept
{
    return display_ ? wl_display_get_fd(display_) : -1;
}

bool WaylandInputDriver::FlushDisplayNonBlocking(bool &out_would_block) noexcept
{
    out_would_block = false;
    if (!display_) {
        return false;
    }
    while (wl_display_flush(display_) < 0) {
        if (errno == EAGAIN) {
            out_would_block = true;
            return true;
        }
        Disconnect();
        return false;
    }
    return true;
}

DisplayPrepareState WaylandInputDriver::PrepareDisplayRead() noexcept
{
    DisplayPrepareState state;
    if (!display_) {
        return state;
    }
    while (wl_display_prepare_read(display_) != 0) {
        if (wl_display_dispatch_pending(display_) < 0) {
            Disconnect();
            return state;
        }
    }

    bool would_block = false;
    if (!FlushDisplayNonBlocking(would_block)) {
        return state;
    }

    state.prepared = true;
    state.need_pollout = would_block;
    return state;
}

void WaylandInputDriver::CancelDisplayRead() noexcept
{
    if (display_) {
        wl_display_cancel_read(display_);
    }
}

bool WaylandInputDriver::ReadAndDispatchEvents() noexcept
{
    if (!display_) {
        return false;
    }
    if (wl_display_read_events(display_) < 0 || wl_display_dispatch_pending(display_) < 0) {
        Disconnect();
        return false;
    }
    return true;
}

InputStatusInfo WaylandInputDriver::Status() const noexcept
{
    return {
        display_ != nullptr && wl_display_get_error(display_) == 0,
        vkbd_ != nullptr,
        vptr_ != nullptr,
        data_dev_ != nullptr,
        own_source_ != nullptr,
        output_width_,
        output_height_,
    };
}

bool WaylandInputDriver::PerformPointer(PointerOp op, std::int32_t x, std::int32_t y,
                                        PointerButton button, double scroll_dx, double scroll_dy,
                                        std::string *diagnostic)
{
    if (!EnsureConnected(kOpRoundtripTimeoutMs, diagnostic)) {
        return false;
    }
    if (!vptr_) {
        if (diagnostic) {
            *diagnostic = "Compositor does not expose zwlr_virtual_pointer_manager_v1";
        }
        return false;
    }

    const std::uint32_t now = MonotonicMs();
    const std::uint32_t max_w = std::max(1U, output_width_);
    const std::uint32_t max_h = std::max(1U, output_height_);

    if (x >= 0 && y >= 0) {
        const std::uint32_t cx = std::min<std::uint32_t>(static_cast<std::uint32_t>(x), max_w - 1U);
        const std::uint32_t cy = std::min<std::uint32_t>(static_cast<std::uint32_t>(y), max_h - 1U);
        last_pointer_x_ = static_cast<std::int32_t>(cx);
        last_pointer_y_ = static_cast<std::int32_t>(cy);
        zwlr_virtual_pointer_v1_motion_absolute(vptr_, now, cx, cy, max_w, max_h);
        zwlr_virtual_pointer_v1_frame(vptr_);
    }

    const std::uint32_t btn = LinuxButtonCode(button);
    switch (op) {
    case PointerOp::Move:
        break;
    case PointerOp::Down:
        zwlr_virtual_pointer_v1_button(vptr_, now, btn, WL_POINTER_BUTTON_STATE_PRESSED);
        zwlr_virtual_pointer_v1_frame(vptr_);
        break;
    case PointerOp::Up:
        zwlr_virtual_pointer_v1_button(vptr_, now, btn, WL_POINTER_BUTTON_STATE_RELEASED);
        zwlr_virtual_pointer_v1_frame(vptr_);
        break;
    case PointerOp::Click:
        zwlr_virtual_pointer_v1_button(vptr_, now, btn, WL_POINTER_BUTTON_STATE_PRESSED);
        zwlr_virtual_pointer_v1_frame(vptr_);
        zwlr_virtual_pointer_v1_button(vptr_, now + 10U, btn, WL_POINTER_BUTTON_STATE_RELEASED);
        zwlr_virtual_pointer_v1_frame(vptr_);
        break;
    case PointerOp::DoubleClick:
        for (std::uint32_t tap = 0; tap < 2U; ++tap) {
            const std::uint32_t base = now + tap * 40U;
            zwlr_virtual_pointer_v1_button(vptr_, base, btn, WL_POINTER_BUTTON_STATE_PRESSED);
            zwlr_virtual_pointer_v1_frame(vptr_);
            zwlr_virtual_pointer_v1_button(vptr_, base + 10U, btn,
                                           WL_POINTER_BUTTON_STATE_RELEASED);
            zwlr_virtual_pointer_v1_frame(vptr_);
        }
        break;
    case PointerOp::Scroll:
        zwlr_virtual_pointer_v1_axis_source(vptr_, WL_POINTER_AXIS_SOURCE_WHEEL);
        if (scroll_dy != 0.0) {
            const int disc = (scroll_dy > 0.0) ? 1 : -1;
            zwlr_virtual_pointer_v1_axis_discrete(vptr_, now, WL_POINTER_AXIS_VERTICAL_SCROLL,
                                                  wl_fixed_from_double(scroll_dy), disc);
        }
        if (scroll_dx != 0.0) {
            const int disc = (scroll_dx > 0.0) ? 1 : -1;
            zwlr_virtual_pointer_v1_axis_discrete(vptr_, now, WL_POINTER_AXIS_HORIZONTAL_SCROLL,
                                                  wl_fixed_from_double(scroll_dx), disc);
        }
        zwlr_virtual_pointer_v1_frame(vptr_);
        break;
    }

    const auto deadline = InputClock::now() + std::chrono::milliseconds(kOpRoundtripTimeoutMs);
    if (!RoundtripBounded(deadline, diagnostic)) {
        Disconnect();
        return false;
    }
    return true;
}

} // namespace prism::input
