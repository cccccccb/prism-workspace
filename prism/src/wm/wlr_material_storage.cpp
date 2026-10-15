#include "wlr_material_storage.hpp"

#include <algorithm>
#include <vector>
extern "C" {
#include <drm_fourcc.h>
#include <wlr/render/allocator.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
}

namespace prism::wm {
struct MaterialStorage::Impl {
    struct Entry {
        wlr_buffer *buffer{};
        wlr_dmabuf_attributes attributes{};
        std::uint64_t bytes{};
    };

    struct Hook {
        wl_listener listener{};
        Impl *owner{};
    } renderer_destroy, renderer_lost, allocator_destroy;

    wlr_allocator *allocator{};
    std::vector<Entry> idle;
    std::uint64_t bytes{};

    Impl(wlr_renderer *renderer, wlr_allocator *a) : allocator(a)
    {
        idle.reserve(SlotLimit);
        for (auto *hook : {&renderer_destroy, &renderer_lost, &allocator_destroy}) {
            wl_list_init(&hook->listener.link);
        }
        if (!renderer || !allocator) {
            allocator = nullptr;
            return;
        }
        Connect(renderer_destroy, renderer->events.destroy);
        Connect(renderer_lost, renderer->events.lost);
        Connect(allocator_destroy, allocator->events.destroy);
    }

    void Connect(Hook &hook, wl_signal &signal)
    {
        hook.owner = this;
        hook.listener.notify = Retire;
        wl_signal_add(&signal, &hook.listener);
    }

    void Disconnect()
    {
        for (auto *hook : {&renderer_destroy, &renderer_lost, &allocator_destroy}) {
            wl_list_remove(&hook->listener.link);
            wl_list_init(&hook->listener.link);
        }
    }

    void Clear()
    {
        for (const auto &entry : idle) {
            wlr_buffer_drop(entry.buffer);
        }
        idle.clear();
        bytes = 0;
    }

    static void Retire(wl_listener *listener, void *)
    {
        auto *self = reinterpret_cast<Hook *>(listener)->owner;
        self->allocator = nullptr;
        self->Disconnect();
        self->Clear();
    }

    ~Impl()
    {
        Disconnect();
        Clear();
    }
};

MaterialStorage::MaterialStorage(wlr_renderer *renderer, wlr_allocator *allocator)
    : impl_(std::make_unique<Impl>(renderer, allocator))
{
}

MaterialStorage::~MaterialStorage() = default;

wlr_buffer *MaterialStorage::Acquire(int width, int height, const wlr_drm_format *format,
                                     bool &reused)
{
    reused = false;
    if (!impl_->allocator) {
        return nullptr;
    }
    const auto found = std::find_if(impl_->idle.begin(), impl_->idle.end(), [&](const auto &entry) {
        return entry.buffer->width == width && entry.buffer->height == height &&
               entry.attributes.format == format->format &&
               std::find(format->modifiers, format->modifiers + format->len,
                         entry.attributes.modifier) != format->modifiers + format->len;
    });
    if (found != impl_->idle.end()) {
        auto *buffer = found->buffer;
        impl_->bytes -= found->bytes;
        impl_->idle.erase(found);
        reused = true;
        return buffer;
    }

    return wlr_allocator_create_buffer(impl_->allocator, width, height, format);
}

void MaterialStorage::Release(wlr_buffer *buffer)
{
    if (!buffer) {
        return;
    }
    Impl::Entry entry;
    entry.buffer = buffer;
    // The producer reference stays in the pool only after all consumers release
    // their locks. GPU ordering remains on the same renderer/context. Referenced
    // storage is dropped normally, never queued for speculative reuse.
    if (!impl_->allocator || buffer->n_locks || !wlr_buffer_get_dmabuf(buffer, &entry.attributes) ||
        entry.attributes.format != DRM_FORMAT_ARGB8888 || entry.attributes.n_planes != 1) {
        wlr_buffer_drop(buffer);
        return;
    }
    entry.bytes = std::uint64_t(entry.attributes.stride[0]) * entry.attributes.height +
                  entry.attributes.offset[0];
    if (!entry.bytes || entry.bytes > ByteLimit) {
        wlr_buffer_drop(buffer);
        return;
    }

    while (impl_->idle.size() >= SlotLimit || impl_->bytes + entry.bytes > ByteLimit) {
        const auto oldest = impl_->idle.front();
        impl_->idle.erase(impl_->idle.begin());
        impl_->bytes -= oldest.bytes;
        wlr_buffer_drop(oldest.buffer);
    }
    impl_->bytes += entry.bytes;
    impl_->idle.push_back(entry);
}

std::size_t MaterialStorage::IdleCount() const
{
    return impl_->idle.size();
}

std::uint64_t MaterialStorage::IdleBytes() const
{
    return impl_->bytes;
}
} // namespace prism::wm
