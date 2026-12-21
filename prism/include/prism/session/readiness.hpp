#pragma once

#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unistd.h>

namespace prism::session {

inline constexpr const char *kReadyFdEnvVar = "PRISM_READY_FD";
inline constexpr std::string_view kReadyToken = "READY\n";

inline bool NotifyServiceReady() noexcept
{
    const char *raw = std::getenv(kReadyFdEnvVar);
    if (!raw || raw[0] == '\0') {
        return false;
    }

    int fd = -1;
    const std::size_t len = std::strlen(raw);
    const auto [end, ec] = std::from_chars(raw, raw + len, fd);
    (void)::unsetenv(kReadyFdEnvVar);

    if (ec != std::errc{} || end != raw + len || fd < 3) {
        return false;
    }

    const char *cursor = kReadyToken.data();
    std::size_t remaining = kReadyToken.size();
    while (remaining > 0U) {
        const ssize_t written = ::write(fd, cursor, remaining);
        if (written > 0) {
            cursor += written;
            remaining -= static_cast<std::size_t>(written);
            continue;
        }
        if (written < 0 && errno == EINTR) {
            continue;
        }
        break;
    }

    (void)::close(fd);
    return remaining == 0U;
}

} // namespace prism::session
