#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

struct wlr_allocator;
struct wlr_buffer;
struct wlr_drm_format;
struct wlr_renderer;

namespace prism::wm {
// Event-thread-only, exact-size storage reuse; no texture, pixels or damage
// history is considered valid on acquisition. The caller must clear the target.
class MaterialStorage {
public:
    static constexpr std::size_t SlotLimit = 8;
    static constexpr std::uint64_t ByteLimit = 32 * 1024 * 1024;
    MaterialStorage(wlr_renderer *renderer, wlr_allocator *allocator);
    ~MaterialStorage();
    wlr_buffer *Acquire(int width, int height, const wlr_drm_format *format, bool &reused);
    void Release(wlr_buffer *buffer);
    std::size_t IdleCount() const;
    std::uint64_t IdleBytes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace prism::wm
