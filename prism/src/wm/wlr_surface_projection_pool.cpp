#include "wlr_surface_projection_p.hpp"

#include <new>

namespace prism::wm::projection_detail {
namespace {
// Event-thread-only reservations include all four lazy slots and survive pool
// retirement until the last allocated buffer is destroyed. Logical bytes only.
constexpr std::uint64_t PixelBudget = 64 * 1024 * 1024;
std::uint64_t reserved_pixels{};
unsigned reserved_pools{};

struct Reservation {
    std::uint64_t pixels{};

    explicit Reservation(std::uint64_t count) : pixels(count)
    {
        reserved_pixels += pixels;
        ++reserved_pools;
    }

    ~Reservation()
    {
        reserved_pixels -= pixels;
        --reserved_pools;
    }
};

struct BufferLifetime {
    wl_listener destroy{};
    std::shared_ptr<Reservation> reservation;

    static void Gone(wl_listener *listener, void *)
    {
        auto *self = reinterpret_cast<BufferLifetime *>(listener);
        wl_list_remove(&self->destroy.link);
        delete self;
    }
};

bool SameFormat(const wlr_drm_format &a, const wlr_drm_format &b)
{
    if (a.format != b.format || a.len != b.len) {
        return false;
    }
    for (std::size_t i = 0; i < a.len; ++i) {
        if (std::find(b.modifiers, b.modifiers + b.len, a.modifiers[i]) == b.modifiers + b.len) {
            return false;
        }
    }
    return true;
}
} // namespace

struct TargetPool::Impl {
    struct Listener {
        wl_listener listener{};
        Impl *owner{};
    } renderer_destroy, renderer_lost, allocator_destroy;

    wlr_renderer *renderer{};
    wlr_allocator *allocator{};
    wlr_swapchain *chain{};
    std::shared_ptr<Reservation> reservation;
    std::array<wlr_buffer *, WLR_SWAPCHAIN_CAP> known{};
    bool retired{};

    Impl(wlr_renderer *r, wlr_allocator *a) : renderer(r), allocator(a)
    {
        Connect(renderer_destroy, r->events.destroy);
        Connect(renderer_lost, r->events.lost);
        Connect(allocator_destroy, a->events.destroy);
    }

    static void Connect(Listener &entry, wl_signal &signal)
    {
        entry.listener.notify = Retire;
        wl_signal_add(&signal, &entry.listener);
    }

    void Reset()
    {
        if (chain) {
            wlr_swapchain_destroy(chain);
            chain = nullptr;
        }
        known = {};
        reservation.reset();
    }

    static void Retire(wl_listener *listener, void *)
    {
        auto *entry = reinterpret_cast<Listener *>(listener);
        entry->owner->retired = true;
        entry->owner->Reset();
        wl_list_remove(&listener->link);
        wl_list_init(&listener->link);
    }

    ~Impl()
    {
        Reset();
        wl_list_remove(&renderer_destroy.listener.link);
        wl_list_remove(&renderer_lost.listener.link);
        wl_list_remove(&allocator_destroy.listener.link);
    }
};

TargetPool::TargetPool() = default;
TargetPool::~TargetPool() = default;

std::unique_ptr<Buffer> TargetPool::Acquire(wlr_renderer *renderer, wlr_allocator *allocator,
                                            int width, int height, bool capacity, bool &allocated)
{
    allocated = false;
    if (!renderer || !allocator || !Bounded({0, 0, double(width), double(height)})) {
        return {};
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>(renderer, allocator);
        impl_->renderer_destroy.owner = impl_.get();
        impl_->renderer_lost.owner = impl_.get();
        impl_->allocator_destroy.owner = impl_.get();
    }
    auto &s = *impl_;
    if (s.retired || s.renderer != renderer || s.allocator != allocator) {
        return {};
    }
    if (capacity) {
        const int rounded_width = (width + 63) / 64 * 64;
        const int rounded_height = (height + 63) / 64 * 64;
        if (Bounded({0, 0, double(rounded_width), double(rounded_height)})) {
            width = rounded_width;
            height = rounded_height;
        }
        if (s.chain && s.chain->width >= width && s.chain->height >= height) {
            width = s.chain->width;
            height = s.chain->height;
        }
    }
    const auto *formats = wlr_renderer_get_texture_formats(renderer, allocator->buffer_caps);
    const auto *format = formats ? wlr_drm_format_set_get(formats, DRM_FORMAT_ARGB8888) : nullptr;
    if (!format) {
        return {};
    }
    if (!s.chain || s.chain->width != width || s.chain->height != height ||
        !SameFormat(s.chain->format, *format)) {
        s.Reset();
        const auto pixels = std::uint64_t(width) * height * WLR_SWAPCHAIN_CAP;
        if (reserved_pools >= 32 || pixels > PixelBudget - reserved_pixels) {
            return {};
        }
        s.reservation = std::make_shared<Reservation>(pixels);
        s.chain = wlr_swapchain_create(allocator, width, height, format);
        if (!s.chain) {
            s.Reset();
            return {};
        }
    }

    auto lease = std::make_unique<Buffer>();
    lease->leased = true;
    lease->buffer = wlr_swapchain_acquire(s.chain, nullptr);
    if (!lease->buffer) {
        return {};
    }
    if (std::find(s.known.begin(), s.known.end(), lease->buffer) == s.known.end()) {
        auto lifetime = std::make_unique<BufferLifetime>();
        lifetime->reservation = s.reservation;
        lifetime->destroy.notify = BufferLifetime::Gone;
        const auto empty = std::find(s.known.begin(), s.known.end(), nullptr);
        if (empty == s.known.end()) {
            return {};
        }
        *empty = lease->buffer;
        wl_signal_add(&lease->buffer->events.destroy, &lifetime->destroy);
        lifetime.release();
        allocated = true;
    }
    return lease;
}

void TargetPool::Submitted(wlr_buffer *buffer)
{
    if (impl_ && impl_->chain) {
        wlr_swapchain_set_buffer_submitted(impl_->chain, buffer);
    }
}
} // namespace prism::wm::projection_detail
