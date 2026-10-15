#pragma once
#include <cstddef>
#include <cstdint>

namespace prism::render_skia {
enum class PaintCachePolicy { Disabled, ExactIsolation };

struct PaintCacheOptions {
    // Admission is opt-in until a workload passes quality and cost gates.
    PaintCachePolicy policy{PaintCachePolicy::Disabled};
    std::size_t budget_bytes{16u * 1024u * 1024u};
    std::size_t max_entries{4};
    std::size_t max_layer_bytes{8u * 1024u * 1024u};
    std::size_t max_side{2048};
    std::size_t builds_per_frame{1};
    std::size_t minimum_draws{8};
    std::size_t minimum_glyphs{64};
};

struct PaintCacheStats {
    std::uint64_t candidates{}, hits{}, misses{}, builds{}, evictions{};
    std::uint64_t policy_bypasses{}, budget_bypasses{}, build_failures{};
    std::uint64_t backing_contract_failures{};
    std::uint64_t resident_bytes{}, retired_bytes{}, peak_bytes{}, live_entries{};
    std::uint64_t reused_draws{}, reused_glyphs{};
};
} // namespace prism::render_skia
