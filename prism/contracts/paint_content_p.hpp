#pragma once

#include "prism/contracts/types.hpp"
#include <cmath>
#include <cstddef>

namespace prism::contracts::paint_detail {
inline constexpr std::size_t CommandLimit = 100000;
inline constexpr std::size_t InstanceDepthLimit = 1024;
inline constexpr std::size_t ScopeDepthLimit = 256;

inline bool ValidInk(const LogicalRect &rect)
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width >= 0 && rect.height >= 0 &&
           std::abs(rect.x) <= 1e6 && std::abs(rect.y) <= 1e6 && rect.width <= 1e6 &&
           rect.height <= 1e6;
}
} // namespace prism::contracts::paint_detail
