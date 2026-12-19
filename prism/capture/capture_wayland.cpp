#include "capture_wayland_p.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <poll.h>
#include <unistd.h>

namespace prism::capture {

namespace {

constexpr int kCaptureTimeoutMs = 2500;

struct SyncWaitState {
    bool done{false};
};

struct FrameCaptureState {
    std::uint32_t manager_version{0};
    bool has_shm_info{false};
    bool buffer_done{false};
    bool frame_ready{false};
    bool frame_failed{false};
    std::uint32_t shm_format{0};
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t stride{0};
    std::uint32_t flags{0};
};

struct ScopedScreencopyFrame {
    zwlr_screencopy_frame_v1 *frame{nullptr};

    void Reset() noexcept
    {
        if (frame) {
            zwlr_screencopy_frame_v1_destroy(frame);
            frame = nullptr;
        }
    }

    ~ScopedScreencopyFrame()
    {
        Reset();
    }
};

static int RemainingMs(CaptureClock::time_point deadline) noexcept
{
    const auto now = CaptureClock::now();
    if (now >= deadline) {
        return 0;
    }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::max<std::int64_t>(1, ms));
}

static bool FlushDisplayBounded(wl_display *display, CaptureClock::time_point deadline,
                                std::string *diagnostic)
{
    while (wl_display_flush(display) < 0) {
        if (errno != EAGAIN) {
            if (diagnostic) {
                *diagnostic = "wl_display_flush failed: " + std::string(std::strerror(errno));
            }
            return false;
        }

        const int rem = RemainingMs(deadline);
        if (rem <= 0) {
            if (diagnostic) {
                *diagnostic = "Timed out flushing Wayland display requests";
            }
            return false;
        }

        pollfd pfd{wl_display_get_fd(display), POLLOUT, 0};
        const int rc = ::poll(&pfd, 1, rem);
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        if (rc <= 0) {
            if (diagnostic) {
                *diagnostic = "Timed out waiting for Wayland display write readiness";
            }
            return false;
        }
    }

    return true;
}

static bool WaitWaylandUntil(wl_display *display, const bool *done_flag, const bool *fail_flag,
                             CaptureClock::time_point deadline, std::string *diagnostic)
{
    while (!(*done_flag) && (!fail_flag || !(*fail_flag))) {
        if (wl_display_dispatch_pending(display) < 0) {
            if (diagnostic) {
                *diagnostic = "Wayland dispatch failed";
            }
            return false;
        }

        if (*done_flag || (fail_flag && *fail_flag)) {
            break;
        }

        while (wl_display_prepare_read(display) != 0) {
            if (wl_display_dispatch_pending(display) < 0) {
                if (diagnostic) {
                    *diagnostic = "Wayland dispatch failed during prepare_read";
                }
                return false;
            }
            if (*done_flag || (fail_flag && *fail_flag)) {
                return true;
            }
        }

        if (!FlushDisplayBounded(display, deadline, diagnostic)) {
            wl_display_cancel_read(display);
            return false;
        }

        const int rem = RemainingMs(deadline);
        if (rem <= 0) {
            wl_display_cancel_read(display);
            if (diagnostic) {
                *diagnostic = "Timed out waiting for Wayland screencopy event";
            }
            return false;
        }

        pollfd pfd{wl_display_get_fd(display), POLLIN, 0};
        const int rc = ::poll(&pfd, 1, rem);
        if (rc < 0) {
            wl_display_cancel_read(display);
            if (errno == EINTR) {
                continue;
            }
            if (diagnostic) {
                *diagnostic = "poll() failed on Wayland display fd";
            }
            return false;
        }

        if (rc == 0) {
            wl_display_cancel_read(display);
            if (diagnostic) {
                *diagnostic = "Timed out waiting for Wayland screencopy event";
            }
            return false;
        }

        if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            wl_display_cancel_read(display);
            if (diagnostic) {
                *diagnostic = "Wayland compositor closed connection during capture";
            }
            return false;
        }

        if (wl_display_read_events(display) < 0 || wl_display_dispatch_pending(display) < 0) {
            if (diagnostic) {
                *diagnostic = "Failed reading Wayland events";
            }
            return false;
        }
    }

    return true;
}

static void SyncCallbackDone(void *data, wl_callback *callback, std::uint32_t)
{
    auto *state = static_cast<SyncWaitState *>(data);
    state->done = true;
    wl_callback_destroy(callback);
}

static const wl_callback_listener kSyncListener = {
    SyncCallbackDone,
};

static bool RoundtripBounded(wl_display *display, CaptureClock::time_point deadline,
                             std::string *diagnostic)
{
    SyncWaitState wait;
    wl_callback *cb = wl_display_sync(display);
    if (!cb) {
        if (diagnostic) {
            *diagnostic = "wl_display_sync failed";
        }
        return false;
    }

    wl_callback_add_listener(cb, &kSyncListener, &wait);
    if (!WaitWaylandUntil(display, &wait.done, nullptr, deadline, diagnostic)) {
        if (!wait.done) {
            wl_callback_destroy(cb);
        }
        return false;
    }

    return true;
}

static void OutputGeometry(void *, wl_output *, std::int32_t, std::int32_t, std::int32_t,
                           std::int32_t, std::int32_t, const char *, const char *, std::int32_t)
{
}

static void OutputMode(void *, wl_output *, std::uint32_t, std::int32_t, std::int32_t, std::int32_t)
{
}

static void OutputDone(void *, wl_output *)
{
}

static void OutputScale(void *, wl_output *, std::int32_t)
{
}

static void OutputName(void *data, wl_output *, const char *name)
{
    auto *entry = static_cast<OutputInfo *>(data);
    if (entry && name) {
        entry->name = name;
    }
}

static void OutputDescription(void *, wl_output *, const char *)
{
}

static const wl_output_listener kOutputListener = {
    OutputGeometry, OutputMode, OutputDone, OutputScale, OutputName, OutputDescription,
};

static void RegistryGlobalCb(void *data, wl_registry *registry, std::uint32_t name,
                             const char *interface, std::uint32_t version)
{
    auto *driver = static_cast<WaylandCaptureDriver *>(data);
    if (driver) {
        driver->OnRegistryGlobal(registry, name, interface, version);
    }
}

static void RegistryGlobalRemoveCb(void *data, wl_registry *, std::uint32_t name)
{
    auto *driver = static_cast<WaylandCaptureDriver *>(data);
    if (driver) {
        driver->OnRegistryGlobalRemove(name);
    }
}

static const wl_registry_listener kRegistryListener = {
    RegistryGlobalCb,
    RegistryGlobalRemoveCb,
};

static void FrameBuffer(void *data, zwlr_screencopy_frame_v1 *, std::uint32_t format,
                        std::uint32_t width, std::uint32_t height, std::uint32_t stride)
{
    auto *state = static_cast<FrameCaptureState *>(data);
    if (!state) {
        return;
    }

    state->has_shm_info = true;
    state->shm_format = format;
    state->width = width;
    state->height = height;
    state->stride = stride;
    if (state->manager_version < 3U) {
        state->buffer_done = true;
    }
}

static void FrameFlags(void *data, zwlr_screencopy_frame_v1 *, std::uint32_t flags)
{
    auto *state = static_cast<FrameCaptureState *>(data);
    if (state) {
        state->flags = flags;
    }
}

static void FrameReady(void *data, zwlr_screencopy_frame_v1 *, std::uint32_t, std::uint32_t,
                       std::uint32_t)
{
    auto *state = static_cast<FrameCaptureState *>(data);
    if (state) {
        state->frame_ready = true;
    }
}

static void FrameFailed(void *data, zwlr_screencopy_frame_v1 *)
{
    auto *state = static_cast<FrameCaptureState *>(data);
    if (state) {
        state->frame_failed = true;
    }
}

static void FrameDamage(void *, zwlr_screencopy_frame_v1 *, std::uint32_t, std::uint32_t,
                        std::uint32_t, std::uint32_t)
{
}

static void FrameLinuxDmabuf(void *, zwlr_screencopy_frame_v1 *, std::uint32_t, std::uint32_t,
                             std::uint32_t)
{
}

static void FrameBufferDone(void *data, zwlr_screencopy_frame_v1 *)
{
    auto *state = static_cast<FrameCaptureState *>(data);
    if (state) {
        state->buffer_done = true;
    }
}

static const zwlr_screencopy_frame_v1_listener kFrameListener = {
    FrameBuffer, FrameFlags,       FrameReady,      FrameFailed,
    FrameDamage, FrameLinuxDmabuf, FrameBufferDone,
};

static std::optional<PixelOrder> ResolvePixelOrder(std::uint32_t shm_format) noexcept
{
    switch (shm_format) {
    case WL_SHM_FORMAT_ARGB8888:
    case WL_SHM_FORMAT_XRGB8888:
        return PixelOrder::Bgrx;
    case WL_SHM_FORMAT_ABGR8888:
    case WL_SHM_FORMAT_XBGR8888:
        return PixelOrder::Rgbx;
    default:
        return std::nullopt;
    }
}

} // namespace

WaylandCaptureDriver::WaylandCaptureDriver(std::string wayland_display)
    : configured_display_(std::move(wayland_display))
{
}

WaylandCaptureDriver::~WaylandCaptureDriver()
{
    Disconnect();
}

void WaylandCaptureDriver::Disconnect() noexcept
{
    for (auto &slot : slots_) {
        slot.ReleaseWayland();
    }
    if (manager_) {
        zwlr_screencopy_manager_v1_destroy(manager_);
        manager_ = nullptr;
    }
    if (shm_) {
        wl_shm_destroy(shm_);
        shm_ = nullptr;
    }
    for (auto &out : outputs_) {
        if (out && out->proxy) {
            wl_output_destroy(out->proxy);
        }
    }
    outputs_.clear();
    if (registry_) {
        wl_registry_destroy(registry_);
        registry_ = nullptr;
    }
    if (display_) {
        wl_display_disconnect(display_);
        display_ = nullptr;
    }
    manager_version_ = 0;
}

void WaylandCaptureDriver::OnRegistryGlobal(wl_registry *registry, std::uint32_t name,
                                            const char *interface, std::uint32_t version)
{
    if (!interface) {
        return;
    }

    const std::string_view iface(interface);
    if (iface == wl_shm_interface.name) {
        shm_ = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1U));
        return;
    }

    if (iface == zwlr_screencopy_manager_v1_interface.name) {
        const std::uint32_t bind_ver = std::min<std::uint32_t>(version, 3U);
        manager_ = static_cast<zwlr_screencopy_manager_v1 *>(
            wl_registry_bind(registry, name, &zwlr_screencopy_manager_v1_interface, bind_ver));
        manager_version_ = bind_ver;
        return;
    }

    if (iface == wl_output_interface.name) {
        auto entry = std::make_unique<OutputInfo>();
        entry->global_name = name;
        const std::uint32_t bind_ver = std::min<std::uint32_t>(version, 4U);
        entry->proxy = static_cast<wl_output *>(
            wl_registry_bind(registry, name, &wl_output_interface, bind_ver));
        if (entry->proxy) {
            wl_output_add_listener(entry->proxy, &kOutputListener, entry.get());
            outputs_.push_back(std::move(entry));
        }
    }
}

void WaylandCaptureDriver::OnRegistryGlobalRemove(std::uint32_t name)
{
    for (auto it = outputs_.begin(); it != outputs_.end(); ++it) {
        if (*it && (*it)->global_name == name) {
            if ((*it)->proxy) {
                wl_output_destroy((*it)->proxy);
            }
            outputs_.erase(it);
            return;
        }
    }
}

std::string WaylandCaptureDriver::ResolveDisplayName() const
{
    if (!configured_display_.empty()) {
        return configured_display_;
    }

    if (const char *env = std::getenv("WAYLAND_DISPLAY"); env && env[0] != '\0') {
        return std::string(env);
    }

    return "wayland-prism-0";
}

bool WaylandCaptureDriver::IsHealthyAndDrain() noexcept
{
    if (!display_ || !shm_ || !manager_) {
        return false;
    }

    if (wl_display_get_error(display_) != 0 || wl_display_dispatch_pending(display_) < 0) {
        return false;
    }

    pollfd pfd{wl_display_get_fd(display_), POLLIN, 0};
    const int rc = ::poll(&pfd, 1, 0);
    if (rc < 0 && errno != EINTR) {
        return false;
    }

    if (rc > 0) {
        if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            return false;
        }
        if ((pfd.revents & POLLIN) != 0) {
            if (wl_display_prepare_read(display_) == 0) {
                if (wl_display_read_events(display_) < 0) {
                    return false;
                }
            }
            if (wl_display_dispatch_pending(display_) < 0) {
                return false;
            }
        }
    }

    return wl_display_get_error(display_) == 0;
}

bool WaylandCaptureDriver::Connect(const std::string &target_display,
                                   CaptureClock::time_point deadline, std::string *diagnostic)
{
    Disconnect();

    display_ = wl_display_connect(target_display.c_str());
    if (!display_) {
        if (diagnostic) {
            *diagnostic = "Failed to connect to Wayland display '" + target_display + "'";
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
    if (!RoundtripBounded(display_, deadline, diagnostic) ||
        !RoundtripBounded(display_, deadline, diagnostic)) {
        Disconnect();
        return false;
    }

    if (!shm_ || !manager_) {
        Disconnect();
        if (diagnostic) {
            *diagnostic =
                "Wayland compositor does not advertise wl_shm or zwlr_screencopy_manager_v1";
        }
        return false;
    }

    return true;
}

OutputInfo *WaylandCaptureDriver::SelectOutput(std::string_view requested_name) noexcept
{
    if (outputs_.empty()) {
        return nullptr;
    }

    if (requested_name.empty()) {
        return outputs_.front().get();
    }

    for (const auto &entry : outputs_) {
        if (entry && entry->name == requested_name) {
            return entry.get();
        }
    }

    return nullptr;
}

FrameSlot *WaylandCaptureDriver::AcquireFreeSlot() noexcept
{
    for (auto &slot : slots_) {
        if (!slot.IsBusy()) {
            return &slot;
        }
    }

    return nullptr;
}

std::shared_ptr<const CapturedFrame> WaylandCaptureDriver::Capture(std::string_view output_name,
                                                                   bool overlay_cursor,
                                                                   std::uint64_t &out_capture_ms,
                                                                   std::string *diagnostic)
{
    const auto start = CaptureClock::now();
    const auto deadline = start + std::chrono::milliseconds(kCaptureTimeoutMs);
    out_capture_ms = 0;

    if (!IsHealthyAndDrain()) {
        const std::string display_name = ResolveDisplayName();
        if (!Connect(display_name, deadline, diagnostic)) {
            return nullptr;
        }
    }

    OutputInfo *target = SelectOutput(output_name);
    if (!target) {
        if (diagnostic) {
            *diagnostic =
                output_name.empty()
                    ? "No active Wayland outputs reported by compositor"
                    : ("Requested Wayland output '" + std::string(output_name) + "' was not found");
        }
        return nullptr;
    }

    FrameCaptureState frame_state;
    frame_state.manager_version = manager_version_;

    ScopedScreencopyFrame scoped_frame{
        zwlr_screencopy_manager_v1_capture_output(manager_, overlay_cursor ? 1 : 0, target->proxy)};
    if (!scoped_frame.frame) {
        Disconnect();
        if (diagnostic) {
            *diagnostic = "zwlr_screencopy_manager_v1_capture_output failed";
        }
        return nullptr;
    }

    zwlr_screencopy_frame_v1_add_listener(scoped_frame.frame, &kFrameListener, &frame_state);
    if (!WaitWaylandUntil(display_, &frame_state.buffer_done, &frame_state.frame_failed, deadline,
                          diagnostic)) {
        scoped_frame.Reset();
        Disconnect();
        return nullptr;
    }

    if (frame_state.frame_failed || !frame_state.has_shm_info) {
        if (diagnostic) {
            *diagnostic = "Compositor did not provide a valid SHM screencopy frame";
        }
        return nullptr;
    }

    const auto pixel_order = ResolvePixelOrder(frame_state.shm_format);
    if (!pixel_order) {
        if (diagnostic) {
            *diagnostic =
                "Unsupported Wayland SHM pixel format: " + std::to_string(frame_state.shm_format);
        }
        return nullptr;
    }

    FrameSlot *slot = AcquireFreeSlot();
    FrameSlot temp_slot;
    FrameSlot *active_slot = slot ? slot : &temp_slot;
    if (!active_slot->Ensure(shm_, frame_state.width, frame_state.height, frame_state.stride,
                             frame_state.shm_format, diagnostic)) {
        return nullptr;
    }

    zwlr_screencopy_frame_v1_copy(scoped_frame.frame, active_slot->buffer);
    const bool waited_copy = WaitWaylandUntil(display_, &frame_state.frame_ready,
                                              &frame_state.frame_failed, deadline, diagnostic);
    scoped_frame.Reset();
    if (!waited_copy) {
        Disconnect();
        return nullptr;
    }

    if (frame_state.frame_failed || !frame_state.frame_ready) {
        if (diagnostic) {
            *diagnostic = "Wayland screencopy frame copy failed";
        }
        return nullptr;
    }

    auto frame = std::make_shared<CapturedFrame>();
    frame->backing = active_slot->mapping;
    frame->output_name = target->name;
    frame->width = frame_state.width;
    frame->height = frame_state.height;
    frame->stride = frame_state.stride;
    frame->pixel_order = *pixel_order;
    frame->y_invert = (frame_state.flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT) != 0U;
    frame->overlay_cursor = overlay_cursor;
    frame->captured_at = CaptureClock::now();

    out_capture_ms = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(frame->captured_at - start).count());
    return frame;
}

} // namespace prism::capture
