#pragma once

#include "prism/contracts/events.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <variant>
#include <vector>

struct wl_buffer;
struct wl_surface;
struct prism_window_decoration_v1;

namespace prism::platform {

class WaylandWindow;

struct WaylandDecorationConfigure {
    std::uint64_t node_id{};
    int width{};
    int header_height{};
    int corner_skirt{};
};

struct WaylandDecorationClosed {
    std::uint64_t node_id{};
};

using WaylandDecorationEvent = std::variant<WaylandDecorationConfigure, WaylandDecorationClosed>;

struct WaylandDecorationInput {
    std::uint64_t node_id{};
    contracts::WindowEvent event;
};

// Generic client-side binding for prism_window_decoration_v1. Owns one
// compositor-mounted wl_surface and its double-buffered SHM pool; contains
// zero UI drawing or application-specific logic.
class WaylandDecoration {
public:
    using PaintCallback = std::function<bool(void *pixels, int width, int height, int stride)>;

    WaylandDecoration();
    ~WaylandDecoration();
    WaylandDecoration(const WaylandDecoration &) = delete;
    WaylandDecoration &operator=(const WaylandDecoration &) = delete;

    bool Open(WaylandWindow &parent, std::uint64_t node_id);
    void Close(bool notify = false) noexcept;

    void SetEventHandler(std::function<void(const WaylandDecorationEvent &)> handler);
    void SetInputHandler(std::function<void(const WaylandDecorationInput &)> handler);

    bool SubmitShm(int width, int height, int input_height, const PaintCallback &paint);
    bool StartMove(std::uint32_t serial);

    std::uint64_t NodeId() const noexcept
    {
        return node_id_;
    }

    bool IsClosed() const noexcept
    {
        return closed_;
    }

    bool IsConfigured() const noexcept
    {
        return configured_;
    }

private:
    friend class WaylandWindow;
    struct ShmBuffer;

    static void OnConfigure(void *data, prism_window_decoration_v1 *deco, std::int32_t width,
                            std::int32_t header_height, std::int32_t corner_skirt);
    static void OnClosed(void *data, prism_window_decoration_v1 *deco);
    static void OnBufferRelease(void *data, wl_buffer *buffer);

    ShmBuffer *AcquireBuffer(int width, int height);
    void ReapBuffers(int width, int height);
    void ApplyInputRegion(int width, int input_height);
    void RouteInput(contracts::WindowEvent event) noexcept;
    void EmitEvent(const WaylandDecorationEvent &event) noexcept;

    WaylandWindow *parent_{nullptr};
    wl_surface *surface_{nullptr};
    prism_window_decoration_v1 *decoration_{nullptr};
    std::uint64_t node_id_{0};
    int configured_width_{0};
    int configured_header_height_{0};
    int configured_corner_skirt_{0};
    int applied_input_width_{-1};
    int applied_input_height_{-1};
    bool configured_{false};
    bool closed_{true};
    std::vector<std::unique_ptr<ShmBuffer>> buffers_;
    std::function<void(const WaylandDecorationEvent &)> event_handler_;
    std::function<void(const WaylandDecorationInput &)> input_handler_;
};

} // namespace prism::platform
