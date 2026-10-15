#pragma once

struct wlr_allocator;
struct wlr_renderer;

namespace prism::wm {
// Owned allocator for GPU-only targets. Null means use the existing allocator.
// The fallback remains borrowed; buffers retain their GBM device independently.
wlr_allocator *CreateOffscreenAllocator(wlr_renderer *renderer, wlr_allocator *fallback);
} // namespace prism::wm
