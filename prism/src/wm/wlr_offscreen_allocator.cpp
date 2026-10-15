#include "wlr_offscreen_allocator.hpp"

#include <algorithm>
#include <fcntl.h>
#include <gbm.h>
#include <memory>
#include <new>
#include <unistd.h>
#include <vector>
extern "C" {
#include <drm_fourcc.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/allocator.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/render/gles2.h>
#include <wlr/render/pass.h>
#include <wlr/render/wlr_renderer.h>
}

namespace prism::wm {
namespace {
struct Device {
    int fd{-1};
    gbm_device *gbm{};

    ~Device()
    {
        if (gbm) {
            gbm_device_destroy(gbm);
        }
        if (fd >= 0) {
            close(fd);
        }
    }
};

struct Storage {
    wlr_buffer base{};
    std::shared_ptr<Device> device;
    gbm_bo *bo{};
    wlr_dmabuf_attributes attributes{};

    ~Storage()
    {
        wlr_dmabuf_attributes_finish(&attributes);
        if (bo) {
            gbm_bo_destroy(bo);
        }
    }

    static void Destroy(wlr_buffer *buffer)
    {
        delete reinterpret_cast<Storage *>(buffer);
    }

    static bool Dmabuf(wlr_buffer *buffer, wlr_dmabuf_attributes *out)
    {
        *out = reinterpret_cast<Storage *>(buffer)->attributes;
        return true;
    }

    bool Export()
    {
        attributes.width = gbm_bo_get_width(bo);
        attributes.height = gbm_bo_get_height(bo);
        attributes.format = gbm_bo_get_format(bo);
        attributes.modifier = gbm_bo_get_modifier(bo);
        const int planes = gbm_bo_get_plane_count(bo);
        if (planes < 1 || planes > WLR_DMABUF_MAX_PLANES) {
            return false;
        }
        for (int i = 0; i < planes; ++i) {
            const int fd = gbm_bo_get_fd_for_plane(bo, i);
            if (fd < 0) {
                return false;
            }
            attributes.fd[i] = fd;
            attributes.stride[i] = gbm_bo_get_stride_for_plane(bo, i);
            attributes.offset[i] = gbm_bo_get_offset(bo, i);
            ++attributes.n_planes;
        }
        return true;
    }
};

const wlr_buffer_impl BufferImpl{Storage::Destroy, Storage::Dmabuf, nullptr, nullptr, nullptr};

struct Allocator {
    wlr_allocator base{};
    std::shared_ptr<Device> device;
    wlr_renderer *renderer{};
    wlr_allocator *fallback{};

    struct Hook {
        wl_listener listener{};
        Allocator *owner{};

        void Disconnect()
        {
            wl_list_remove(&listener.link);
            wl_list_init(&listener.link);
        }
    } renderer_destroy, renderer_lost, fallback_destroy;

    static void RendererGone(wl_listener *listener, void *)
    {
        auto *hook = reinterpret_cast<Hook *>(listener);
        hook->owner->renderer = nullptr;
        hook->Disconnect();
    }

    static void FallbackGone(wl_listener *listener, void *)
    {
        auto *hook = reinterpret_cast<Hook *>(listener);
        hook->owner->fallback = nullptr;
        hook->Disconnect();
    }

    ~Allocator()
    {
        renderer_destroy.Disconnect();
        renderer_lost.Disconnect();
        fallback_destroy.Disconnect();
    }

    static void Destroy(wlr_allocator *allocator)
    {
        delete reinterpret_cast<Allocator *>(allocator);
    }

    bool Validate(wlr_buffer *buffer)
    {
        auto *pass = wlr_renderer_begin_buffer_pass(renderer, buffer, nullptr);
        if (!pass) {
            return false;
        }
        wlr_render_rect_options clear{};
        clear.box = {0, 0, buffer->width, buffer->height};
        clear.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
        wlr_render_pass_add_rect(pass, &clear);
        if (!wlr_render_pass_submit(pass)) {
            return false;
        }
        auto *texture = wlr_texture_from_buffer(renderer, buffer);
        if (!texture) {
            return false;
        }
        wlr_texture_destroy(texture);
        return true;
    }

    wlr_buffer *Allocate(int width, int height, const wlr_drm_format *format)
    {
        if (!renderer) {
            return nullptr;
        }
        const auto *formats = wlr_renderer_get_texture_formats(renderer, WLR_BUFFER_CAP_DMABUF);
        const auto *sample = formats ? wlr_drm_format_set_get(formats, format->format) : nullptr;
        std::vector<uint64_t> modifiers;
        for (size_t i = 0; sample && i < format->len; ++i) {
            const auto modifier = format->modifiers[i];
            if (modifier != DRM_FORMAT_MOD_INVALID && modifier != DRM_FORMAT_MOD_LINEAR &&
                std::find(sample->modifiers, sample->modifiers + sample->len, modifier) !=
                    sample->modifiers + sample->len) {
                modifiers.push_back(modifier);
            }
        }

        auto storage = std::make_unique<Storage>();
        storage->device = device;
        if (!modifiers.empty()) {
            storage->bo = gbm_bo_create_with_modifiers2(device->gbm, width, height, format->format,
                                                        modifiers.data(), modifiers.size(),
                                                        GBM_BO_USE_RENDERING);
        }
        if (storage->bo && storage->Export() &&
            std::find(modifiers.begin(), modifiers.end(), storage->attributes.modifier) !=
                modifiers.end()) {
            wlr_buffer_init(&storage->base, &BufferImpl, width, height);
            auto *buffer = &storage.release()->base;
            if (Validate(buffer)) {
                return buffer;
            }
            wlr_buffer_drop(buffer);
        }

        return fallback ? wlr_allocator_create_buffer(fallback, width, height, format) : nullptr;
    }

    static wlr_buffer *Create(wlr_allocator *allocator, int width, int height,
                              const wlr_drm_format *format)
    {
        try {
            return reinterpret_cast<Allocator *>(allocator)->Allocate(width, height, format);
        } catch (const std::bad_alloc &) {
            return nullptr;
        }
    }
};

const wlr_allocator_interface AllocatorImpl{Allocator::Create, Allocator::Destroy};
} // namespace

wlr_allocator *CreateOffscreenAllocator(wlr_renderer *renderer, wlr_allocator *fallback)
{
    if (!renderer || !fallback || !wlr_renderer_is_gles2(renderer) ||
        !(fallback->buffer_caps & WLR_BUFFER_CAP_DMABUF)) {
        return nullptr;
    }
    const int fd = wlr_renderer_get_drm_fd(renderer);
    if (fd < 0) {
        return nullptr;
    }
    auto device = std::make_shared<Device>();
    device->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (device->fd < 0) {
        return nullptr;
    }
    device->gbm = gbm_create_device(device->fd);
    if (!device->gbm) {
        return nullptr;
    }

    auto *allocator = new Allocator;
    allocator->device = std::move(device);
    allocator->renderer = renderer;
    allocator->fallback = fallback;
    wlr_allocator_init(&allocator->base, &AllocatorImpl, WLR_BUFFER_CAP_DMABUF);
    allocator->renderer_destroy.owner = allocator;
    allocator->renderer_destroy.listener.notify = Allocator::RendererGone;
    wl_signal_add(&renderer->events.destroy, &allocator->renderer_destroy.listener);
    allocator->renderer_lost.owner = allocator;
    allocator->renderer_lost.listener.notify = Allocator::RendererGone;
    wl_signal_add(&renderer->events.lost, &allocator->renderer_lost.listener);
    allocator->fallback_destroy.owner = allocator;
    allocator->fallback_destroy.listener.notify = Allocator::FallbackGone;
    wl_signal_add(&fallback->events.destroy, &allocator->fallback_destroy.listener);
    return &allocator->base;
}
} // namespace prism::wm
