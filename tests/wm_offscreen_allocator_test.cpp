#include "../prism/src/wm/wlr_material_storage.hpp"
#include "../prism/src/wm/wlr_offscreen_allocator.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fcntl.h>
#include <stdexcept>
#include <unistd.h>
extern "C" {
#include <drm_fourcc.h>
#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/render/allocator.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/render/gles2.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
}

namespace {
void Require(bool value, const char *message)
{
    if (!value) {
        throw std::runtime_error(message);
    }
}

void CheckStorage(wlr_renderer *renderer, wlr_allocator *allocator, const wlr_drm_format *format)
{
    prism::wm::MaterialStorage storage(renderer, allocator);
    bool reused{};
    auto *first = storage.Acquire(64, 64, format, reused);
    Require(first && !reused, "Initial allocation failed");
    storage.Release(first);
    Require(storage.IdleCount() == 1, "Released storage not retained");
    auto *second = storage.Acquire(64, 64, format, reused);
    Require(second == first && reused && storage.IdleCount() == 0, "Exact storage reuse failed");
    wlr_buffer_lock(second);
    storage.Release(second);
    Require(storage.IdleCount() == 0, "Consumer-locked storage retained");
    wlr_buffer_unlock(second);

    for (int i = 0; i < 12; ++i) {
        auto *buffer = storage.Acquire(32 + i * 8, 32, format, reused);
        Require(buffer && !reused, "Different size reused");
        storage.Release(buffer);
        Require(storage.IdleCount() <= prism::wm::MaterialStorage::SlotLimit &&
                    storage.IdleBytes() <= prism::wm::MaterialStorage::ByteLimit,
                "Storage budget exceeded");
    }
    Require(storage.IdleCount() == 8, "Idle slot eviction failed");
    auto *evicted = storage.Acquire(32, 32, format, reused);
    Require(evicted && !reused, "Oldest idle storage was not evicted");
    storage.Release(evicted);

    wl_signal_emit_mutable(&renderer->events.lost, nullptr);
    Require(storage.IdleCount() == 0 && storage.IdleBytes() == 0,
            "Lost renderer retained idle storage");
    Require(!storage.Acquire(64, 64, format, reused), "Retired storage accepted work");
}

void Run()
{
    Require(!prism::wm::CreateOffscreenAllocator(nullptr, nullptr), "Null capability fallback");
    auto *display = wl_display_create();
    auto *backend = wlr_headless_backend_create(wl_display_get_event_loop(display));
    const int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
    Require(fd >= 0, "Render node unavailable");
    auto *renderer = wlr_gles2_renderer_create_with_drm_fd(fd);
    Require(renderer, "GLES renderer unavailable");
    auto *fallback = wlr_allocator_autocreate(backend, renderer);
    Require(fallback, "Fallback allocator unavailable");
    auto *allocator = prism::wm::CreateOffscreenAllocator(renderer, fallback);
    Require(allocator, "Offscreen allocator unavailable");
    const auto *formats = wlr_renderer_get_texture_formats(renderer, allocator->buffer_caps);
    const auto *format = wlr_drm_format_set_get(formats, DRM_FORMAT_ARGB8888);
    Require(format, "ARGB format unavailable");
    auto *buffer = wlr_allocator_create_buffer(allocator, 64, 64, format);
    Require(buffer, "GPU-only allocation failed");
    wlr_dmabuf_attributes attributes{};
    Require(wlr_buffer_get_dmabuf(buffer, &attributes), "DMA-BUF export failed");
    Require(std::find(format->modifiers, format->modifiers + format->len, attributes.modifier) !=
                format->modifiers + format->len,
            "Unadvertised modifier");
    std::printf("offscreen modifier=%016llx planes=%d stride=%u\n",
                static_cast<unsigned long long>(attributes.modifier), attributes.n_planes,
                attributes.stride[0]);

    auto *pass = wlr_renderer_begin_buffer_pass(renderer, buffer, nullptr);
    Require(pass, "Render import failed");
    wlr_render_rect_options rect{};
    rect.box = {0, 0, 64, 64};
    rect.color = {0.5f, 0, 0, 0.5f};
    rect.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
    wlr_render_pass_add_rect(pass, &rect);
    Require(wlr_render_pass_submit(pass), "Submit failed");
    auto *texture = wlr_texture_from_buffer(renderer, buffer);
    Require(texture, "Sampling import failed");
    std::array<unsigned char, 64 * 64 * 4> pixels{};
    wlr_texture_read_pixels_options read{};
    read.data = pixels.data();
    read.format = DRM_FORMAT_ABGR8888;
    read.stride = 64 * 4;
    Require(wlr_texture_read_pixels(texture, &read), "Readback failed");
    Require(pixels[0] >= 127 && pixels[0] <= 128 && pixels[1] == 0 && pixels[2] == 0 &&
                pixels[3] >= 127 && pixels[3] <= 128,
            "Premultiplied alpha pixel changed");
    wlr_texture_destroy(texture);

    // Device and exported plane FDs must outlive allocator ownership.
    wlr_buffer_lock(buffer);
    wlr_buffer_drop(buffer);
    wlr_allocator_destroy(allocator);
    Require(fcntl(attributes.fd[0], F_GETFD) >= 0, "Borrowed buffer lost its device/FD");
    texture = wlr_texture_from_buffer(renderer, buffer);
    Require(texture, "Borrowed buffer import after allocator destruction failed");
    wlr_texture_destroy(texture);
    wlr_buffer_unlock(buffer);

    allocator = prism::wm::CreateOffscreenAllocator(renderer, fallback);
    Require(allocator, "Second allocator unavailable");
    CheckStorage(renderer, allocator, format);
    Require(!wlr_allocator_create_buffer(allocator, 64, 64, format), "Lost renderer accepted work");
    wlr_allocator_destroy(allocator);
    wlr_allocator_destroy(fallback);
    wlr_renderer_destroy(renderer);
    wlr_backend_destroy(backend);
    wl_display_destroy(display);
    close(fd);
}
} // namespace

int main()
{
    try {
        Run();
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
