#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace prism::runtime::retained_detail {
// Logical owned storage, with conservative shared/map bookkeeping allowances.
// This is admission accounting, not allocator instrumentation or an RSS limit.
inline constexpr std::uint64_t shared_bytes = 64;
inline constexpr std::uint64_t map_node_bytes = 4 * sizeof(void *);

inline std::uint64_t Text(const std::string &text) noexcept
{
    return text.capacity() + 1;
}

template <typename T> std::uint64_t Storage(const std::vector<T> &values) noexcept
{
    return values.capacity() * sizeof(T);
}

inline std::uint64_t Texts(const std::vector<std::string> &values) noexcept
{
    auto bytes = Storage(values);
    for (const auto &text : values) {
        bytes += Text(text);
    }
    return bytes;
}
} // namespace prism::runtime::retained_detail
