#include "prism/platform/wayland_decoration.hpp"

#include "prism-window-decoration-v1-client.h"
#include "prism/platform/wayland_window.hpp"

#include <algorithm>
#include <cstddef>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

namespace prism::platform {

struct WaylandDecoration::ShmBuffer {
    wl_buffer *handle{nullptr};
    void *pixels{MAP_FAILED};
    std::size_t bytes{0};
    int width{0};
    int height{0};
    bool busy{false};

    ~ShmBuffer()
    {
        if (handle) {
            wl_buffer_destroy(handle);
        }
        if (pixels != MAP_FAILED) {
            munmap(pixels, bytes);
        }
    }
};

WaylandDecoration::WaylandDecoration() = default;

WaylandDecoration::~WaylandDecoration()
{
    Close(false);
}

void WaylandDecoration::SetEventHandler(std::function<void(const WaylandDecorationEvent &)> handler)
{
    event_handler_ = std::move(handler);
}

void WaylandDecoration::SetInputHandler(std::function<void(const WaylandDecorationInput &)> handler)
{
    input_handler_ = std::move(handler);
}

bool WaylandDecoration::Open(WaylandWindow &parent, std::uint64_t node_id)
{
    Close(false);
    if (!node_id || !parent.compositor_ || !parent.shm_ || !parent.decoration_manager_ ||
        parent.closing_ || parent.failed_) {
        return false;
    }

    wl_surface *surface = wl_compositor_create_surface(parent.compositor_);
    if (!surface) {
        return false;
    }

    const auto hi = static_cast<std::uint32_t>(node_id >> 32U);
    const auto lo = static_cast<std::uint32_t>(node_id & 0xFFFFFFFFU);
    prism_window_decoration_v1 *deco = prism_window_decoration_manager_v1_bind_decoration(
        parent.decoration_manager_, surface, hi, lo);
    if (!deco) {
        wl_surface_destroy(surface);
        return false;
    }

    static const prism_window_decoration_v1_listener kListener{
        .configure = OnConfigure,
        .closed = OnClosed,
    };
    if (prism_window_decoration_v1_add_listener(deco, &kListener, this) < 0) {
        prism_window_decoration_v1_destroy(deco);
        wl_surface_destroy(surface);
        return false;
    }

    parent_ = &parent;
    surface_ = surface;
    decoration_ = deco;
    node_id_ = node_id;
    configured_ = false;
    closed_ = false;
    applied_input_width_ = -1;
    applied_input_height_ = -1;
    parent.decorations_.push_back(this);
    wl_display_flush(parent.display_);
    return true;
}

void WaylandDecoration::Close(bool notify) noexcept
{
    const bool was_closed = closed_;
    const std::uint64_t node_id = node_id_;
    closed_ = true;
    configured_ = false;

    if (parent_) {
        if (parent_->pointer_focus_surface_ == surface_) {
            parent_->pointer_focus_surface_ = nullptr;
        }
        if (parent_->keyboard_focus_surface_ == surface_) {
            parent_->keyboard_focus_surface_ = nullptr;
        }
        std::erase(parent_->decorations_, this);
        parent_ = nullptr;
    }

    if (decoration_) {
        prism_window_decoration_v1_destroy(decoration_);
        decoration_ = nullptr;
    }
    if (surface_) {
        wl_surface_destroy(surface_);
        surface_ = nullptr;
    }

    buffers_.clear();
    applied_input_width_ = -1;
    applied_input_height_ = -1;

    if (notify && !was_closed && node_id != 0U) {
        EmitEvent(WaylandDecorationClosed{node_id});
    }
}

void WaylandDecoration::OnConfigure(void *data, prism_window_decoration_v1 *, std::int32_t width,
                                    std::int32_t header_height, std::int32_t corner_skirt)
{
    auto *self = static_cast<WaylandDecoration *>(data);
    if (!self || self->closed_) {
        return;
    }
    self->configured_width_ = std::clamp<int>(width, 1, 4096);
    self->configured_header_height_ = std::clamp<int>(header_height, 1, 512);
    self->configured_corner_skirt_ = std::clamp<int>(corner_skirt, 0, 256);
    self->configured_ = true;
    self->EmitEvent(WaylandDecorationConfigure{self->node_id_, self->configured_width_,
                                               self->configured_header_height_,
                                               self->configured_corner_skirt_});
}

void WaylandDecoration::OnClosed(void *data, prism_window_decoration_v1 *)
{
    auto *self = static_cast<WaylandDecoration *>(data);
    if (!self || self->closed_) {
        return;
    }
    self->Close(true);
}

void WaylandDecoration::OnBufferRelease(void *data, wl_buffer *)
{
    auto *buffer = static_cast<ShmBuffer *>(data);
    if (buffer) {
        buffer->busy = false;
    }
}

void WaylandDecoration::ReapBuffers(int width, int height)
{
    for (auto it = buffers_.begin(); it != buffers_.end();) {
        const auto &buf = *it;
        if (!buf->busy && (buf->width != width || buf->height != height)) {
            it = buffers_.erase(it);
        } else {
            ++it;
        }
    }
}

WaylandDecoration::ShmBuffer *WaylandDecoration::AcquireBuffer(int width, int height)
{
    if (!parent_ || !parent_->shm_) {
        return nullptr;
    }
    ReapBuffers(width, height);
    for (auto &buf : buffers_) {
        if (!buf->busy && buf->width == width && buf->height == height) {
            return buf.get();
        }
    }
    if (buffers_.size() >= 4U) {
        return nullptr;
    }

    const std::size_t stride = static_cast<std::size_t>(width) * 4U;
    const std::size_t bytes = stride * static_cast<std::size_t>(height);
    const int fd = memfd_create("prism-decoration", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
        if (fd >= 0) {
            close(fd);
        }
        return nullptr;
    }

    void *pixels = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) {
        close(fd);
        return nullptr;
    }

    wl_shm_pool *pool = wl_shm_create_pool(parent_->shm_, fd, static_cast<int>(bytes));
    wl_buffer *handle =
        pool ? wl_shm_pool_create_buffer(pool, 0, width, height, static_cast<int>(stride),
                                         WL_SHM_FORMAT_ARGB8888)
             : nullptr;
    if (pool) {
        wl_shm_pool_destroy(pool);
    }
    close(fd);
    if (!handle) {
        munmap(pixels, bytes);
        return nullptr;
    }

    auto buf = std::make_unique<ShmBuffer>();
    buf->handle = handle;
    buf->pixels = pixels;
    buf->bytes = bytes;
    buf->width = width;
    buf->height = height;
    static const wl_buffer_listener kBufferListener{.release = OnBufferRelease};
    wl_buffer_add_listener(handle, &kBufferListener, buf.get());
    buffers_.push_back(std::move(buf));
    return buffers_.back().get();
}

void WaylandDecoration::ApplyInputRegion(int width, int input_height)
{
    if (!parent_ || !parent_->compositor_ || !surface_) {
        return;
    }
    const int clamped_h = std::max(0, input_height);
    if (applied_input_width_ == width && applied_input_height_ == clamped_h) {
        return;
    }

    wl_region *region = wl_compositor_create_region(parent_->compositor_);
    if (!region) {
        return;
    }
    if (width > 0 && clamped_h > 0) {
        wl_region_add(region, 0, 0, width, clamped_h);
    }
    wl_surface_set_input_region(surface_, region);
    wl_region_destroy(region);
    applied_input_width_ = width;
    applied_input_height_ = clamped_h;
}

bool WaylandDecoration::SubmitShm(int width, int height, int input_height,
                                  const PaintCallback &paint)
{
    if (closed_ || !surface_ || !parent_ || !paint || width <= 0 || height <= 0 || width > 4096 ||
        height > 4096) {
        return false;
    }

    ShmBuffer *buf = AcquireBuffer(width, height);
    if (!buf) {
        return false;
    }

    if (!paint(buf->pixels, width, height, width * 4)) {
        return false;
    }

    buf->busy = true;
    ApplyInputRegion(width, input_height);
    wl_surface_attach(surface_, buf->handle, 0, 0);
    wl_surface_damage_buffer(surface_, 0, 0, width, height);
    wl_surface_commit(surface_);
    wl_display_flush(parent_->display_);
    return true;
}

bool WaylandDecoration::StartMove(std::uint32_t serial)
{
    if (closed_ || !decoration_ || !parent_ || !parent_->display_) {
        return false;
    }
    prism_window_decoration_v1_start_move(decoration_, serial);
    wl_display_flush(parent_->display_);
    return true;
}

void WaylandDecoration::RouteInput(contracts::WindowEvent event) noexcept
{
    if (closed_ || !input_handler_) {
        return;
    }
    try {
        input_handler_(WaylandDecorationInput{node_id_, std::move(event)});
    } catch (...) {
    }
}

void WaylandDecoration::EmitEvent(const WaylandDecorationEvent &event) noexcept
{
    if (!event_handler_) {
        return;
    }
    try {
        event_handler_(event);
    } catch (...) {
    }
}

void WaylandWindow::CloseDecorations(bool notify) noexcept
{
    while (!decorations_.empty()) {
        WaylandDecoration *deco = decorations_.back();
        deco->Close(notify);
    }
}

} // namespace prism::platform
