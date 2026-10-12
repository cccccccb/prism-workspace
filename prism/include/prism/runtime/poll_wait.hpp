#pragma once
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <poll.h>
#include <span>

namespace prism::runtime {
// Cumulative wall time inside poll on one owner thread, including interrupted
// calls and syscall overhead. This is neither thread CPU time nor GPU time.
struct PollWaitStats {
    std::uint64_t duration_ns{}, count{}, zero_timeout_count{};
};

inline int PollWithStats(std::span<pollfd> sources, int timeout, PollWaitStats &stats)
{
    const auto start = std::chrono::steady_clock::now();
    const int result = poll(sources.data(), sources.size(), timeout);
    const int poll_error = errno;
    const auto elapsed = std::chrono::steady_clock::now() - start;

    stats.duration_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    ++stats.count;
    stats.zero_timeout_count += timeout == 0;

    errno = poll_error;
    return result;
}
} // namespace prism::runtime
