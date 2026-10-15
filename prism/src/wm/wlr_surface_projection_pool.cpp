#include "wlr_surface_projection_p.hpp"

namespace prism::wm::projection_detail {
namespace {
// Event-thread-only reservations include all four lazy slots and survive pool
// retirement until the last allocated buffer is destroyed. Logical bytes only.
// Reserve 32 MiB of the existing 256 MiB logical cache budget for material idle storage.
constexpr std::uint64_t PixelBudget = 56 * 1024 * 1024;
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
    bool retired{}, active{true}, capacity{};
    std::uint64_t idle_since{};

    static auto &Pools()
    {
        static std::vector<std::shared_ptr<Impl>> pools;
        return pools;
    }

    static void Release(std::shared_ptr<Impl> &pool)
    {
        static std::uint64_t sequence{};
        if (pool) {
            pool->active = false;
            pool->idle_since = ++sequence;
            pool.reset();
        }
    }

    static bool EvictIdle()
    {
        auto &pools = Pools();
        auto oldest = pools.end();
        for (auto it = pools.begin(); it != pools.end(); ++it) {
            if (!(*it)->active &&
                (oldest == pools.end() || (*it)->idle_since < (*oldest)->idle_since)) {
                oldest = it;
            }
        }
        if (oldest == pools.end()) {
            return false;
        }
        pools.erase(oldest);
        return true;
    }

    Impl(wlr_renderer *r, wlr_allocator *a) : renderer(r), allocator(a)
    {
        renderer_destroy.owner = this;
        renderer_lost.owner = this;
        allocator_destroy.owner = this;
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

    void Disconnect()
    {
        for (auto *entry : {&renderer_destroy, &renderer_lost, &allocator_destroy}) {
            wl_list_remove(&entry->listener.link);
            wl_list_init(&entry->listener.link);
        }
    }

    static void Retire(wl_listener *listener, void *)
    {
        auto *self = reinterpret_cast<Listener *>(listener)->owner;
        self->retired = true;
        self->Disconnect();
        self->Reset();
        // Active borrowers retain a retired handle; idle entries die here.
        std::erase_if(Pools(), [self](const auto &pool) { return pool.get() == self; });
    }

    ~Impl()
    {
        Reset();
        Disconnect();
    }
};

TargetPool::TargetPool() = default;

TargetPool::~TargetPool()
{
    Impl::Release(impl_);
}

std::unique_ptr<Buffer> TargetPool::Acquire(wlr_renderer *renderer, wlr_allocator *allocator,
                                            int width, int height, bool capacity, bool &allocated)
{
    allocated = false;
    if (!renderer || !allocator || !Bounded({0, 0, double(width), double(height)})) {
        return {};
    }
    if (impl_ && (impl_->retired || impl_->renderer != renderer || impl_->allocator != allocator)) {
        return {};
    }
    if (capacity) {
        const int rounded_width = (width + 63) / 64 * 64;
        const int rounded_height = (height + 63) / 64 * 64;
        if (Bounded({0, 0, double(rounded_width), double(rounded_height)})) {
            width = rounded_width;
            height = rounded_height;
        }
        if (impl_ && impl_->capacity && impl_->chain && impl_->chain->width >= width &&
            impl_->chain->height >= height) {
            width = impl_->chain->width;
            height = impl_->chain->height;
        }
    }
    const auto *formats = wlr_renderer_get_texture_formats(renderer, allocator->buffer_caps);
    const auto *format = formats ? wlr_drm_format_set_get(formats, DRM_FORMAT_ARGB8888) : nullptr;
    if (!format) {
        return {};
    }
    if (impl_ && (impl_->capacity != capacity || impl_->chain->width != width ||
                  impl_->chain->height != height || !SameFormat(impl_->chain->format, *format))) {
        Impl::Release(impl_);
    }
    if (!impl_) {
        for (const auto &pool : Impl::Pools()) {
            if (!pool->active && !pool->retired && pool->renderer == renderer &&
                pool->allocator == allocator && pool->capacity == capacity &&
                pool->chain->width == width && pool->chain->height == height &&
                SameFormat(pool->chain->format, *format)) {
                impl_ = pool;
                impl_->active = true;
                break;
            }
        }
    }
    if (!impl_) {
        const auto pixels = std::uint64_t(width) * height * WLR_SWAPCHAIN_CAP;
        while (reserved_pools >= 32 || pixels > PixelBudget - reserved_pixels) {
            if (!Impl::EvictIdle()) {
                return {};
            }
        }
        auto pool = std::make_shared<Impl>(renderer, allocator);
        pool->capacity = capacity;
        pool->reservation = std::make_shared<Reservation>(pixels);
        pool->chain = wlr_swapchain_create(allocator, width, height, format);
        if (!pool->chain) {
            return {};
        }
        impl_ = pool;
        Impl::Pools().push_back(std::move(pool));
    }
    auto &s = *impl_;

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
