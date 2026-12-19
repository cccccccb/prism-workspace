#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "wlr-screencopy-unstable-v1-client-protocol.h"

#include <sys/mman.h>
#include <wayland-client.h>

namespace prism::capture {

using CaptureClock = std::chrono::steady_clock;

enum class PixelOrder : std::uint8_t {
    Bgrx,
    Rgbx,
};

struct ShmMapping {
    int fd{-1};
    void *mapped{MAP_FAILED};
    std::size_t size{0};

    ~ShmMapping();

    bool Allocate(std::size_t bytes, std::string *diagnostic);
    void Release() noexcept;
};

struct CapturedFrame {
    std::shared_ptr<ShmMapping> backing;
    std::string output_name;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t stride{0};
    PixelOrder pixel_order{PixelOrder::Bgrx};
    bool y_invert{false};
    bool overlay_cursor{true};
    CaptureClock::time_point captured_at{};

    const std::uint8_t *Data() const noexcept
    {
        return backing ? static_cast<const std::uint8_t *>(backing->mapped) : nullptr;
    }
};

struct OutputInfo {
    std::uint32_t global_name{0};
    wl_output *proxy{nullptr};
    std::string name;
};

struct FrameSlot {
    std::shared_ptr<ShmMapping> mapping;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t stride{0};
    std::uint32_t format{0};
    wl_shm_pool *pool{nullptr};
    wl_buffer *buffer{nullptr};

    ~FrameSlot();

    void ReleaseWayland() noexcept;
    void ResetAll() noexcept;
    bool IsBusy() const noexcept;
    bool Ensure(wl_shm *shm, std::uint32_t w, std::uint32_t h, std::uint32_t s, std::uint32_t fmt,
                std::string *diagnostic);
};

class WaylandCaptureDriver {
public:
    explicit WaylandCaptureDriver(std::string wayland_display = {});
    ~WaylandCaptureDriver();

    WaylandCaptureDriver(const WaylandCaptureDriver &) = delete;
    WaylandCaptureDriver &operator=(const WaylandCaptureDriver &) = delete;

    std::shared_ptr<const CapturedFrame> Capture(std::string_view output_name, bool overlay_cursor,
                                                 std::uint64_t &out_capture_ms,
                                                 std::string *diagnostic);

    void Disconnect() noexcept;

    void OnRegistryGlobal(wl_registry *registry, std::uint32_t name, const char *interface,
                          std::uint32_t version);
    void OnRegistryGlobalRemove(std::uint32_t name);

private:
    static constexpr std::size_t kSlotCount = 3U;

    bool IsHealthyAndDrain() noexcept;
    bool Connect(const std::string &target_display, CaptureClock::time_point deadline,
                 std::string *diagnostic);
    std::string ResolveDisplayName() const;
    OutputInfo *SelectOutput(std::string_view requested_name) noexcept;
    FrameSlot *AcquireFreeSlot() noexcept;

    std::string configured_display_;
    wl_display *display_{nullptr};
    wl_registry *registry_{nullptr};
    wl_shm *shm_{nullptr};
    zwlr_screencopy_manager_v1 *manager_{nullptr};
    std::uint32_t manager_version_{0};
    std::vector<std::unique_ptr<OutputInfo>> outputs_;
    FrameSlot slots_[kSlotCount];
};

} // namespace prism::capture
