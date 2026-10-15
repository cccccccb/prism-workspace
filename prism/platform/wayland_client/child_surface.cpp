#include "child_surface_p.hpp"

#include <atomic>
#include <limits>

namespace prism::platform {
std::uint64_t AllocateWaylandSurfaceLifetime() noexcept
{
    static std::atomic<std::uint64_t> next{1};
    auto value = next.load(std::memory_order_relaxed);
    while (value && value != std::numeric_limits<std::uint64_t>::max()) {
        if (next.compare_exchange_weak(value, value + 1, std::memory_order_relaxed)) {
            return value;
        }
    }
    return 0;
}

} // namespace prism::platform
