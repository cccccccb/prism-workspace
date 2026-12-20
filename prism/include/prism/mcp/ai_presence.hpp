#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace prism::mcp {

namespace detail {

inline std::string ResolveWmIpcSocketPath()
{
    if (const char *explicit_sock = std::getenv("PRISMSOCK");
        explicit_sock && explicit_sock[0] != '\0') {
        return explicit_sock;
    }

    const char *runtime_dir = std::getenv("XDG_RUNTIME_DIR");
    if (!runtime_dir || runtime_dir[0] == '\0') {
        return {};
    }

    return (std::filesystem::path(runtime_dir) / "prism-ipc.sock").string();
}

inline std::string SanitizePresenceToken(std::string_view raw)
{
    std::string out;
    out.reserve(std::min<std::size_t>(raw.size(), 48U));
    for (const char ch : raw) {
        if (out.size() >= 48U) {
            break;
        }
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == ':') {
            out.push_back(ch);
        } else if (ch == ' ') {
            out.push_back('_');
        }
    }
    return out;
}

} // namespace detail

// Fire-and-forget bounded (<= 25ms) AI rim & aurora presence notification to prism-wm.
// Never throws and never stalls the caller if prism-wm is offline or busy.
inline void PulseAiHighlight(std::string_view target_selector, std::string_view activity_label,
                             std::uint64_t ttl_ms = 2200) noexcept
{
    try {
        const std::string sock_path = detail::ResolveWmIpcSocketPath();
        if (sock_path.empty() || sock_path.size() >= sizeof(sockaddr_un::sun_path)) {
            return;
        }

        const std::string selector = target_selector.empty()
                                         ? std::string("pulse")
                                         : detail::SanitizePresenceToken(target_selector);
        const std::string label = detail::SanitizePresenceToken(activity_label);
        if (selector.empty()) {
            return;
        }

        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            return;
        }

        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, sock_path.data(), sock_path.size());

        bool connected =
            (::connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) == 0);
        if (!connected && errno == EINPROGRESS) {
            pollfd pfd{fd, POLLOUT, 0};
            if (::poll(&pfd, 1, 25) > 0 && (pfd.revents & POLLOUT) != 0) {
                int so_err = 0;
                socklen_t len = sizeof(so_err);
                connected =
                    (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &len) == 0 && so_err == 0);
            }
        }

        if (connected) {
            std::string wire = "highlight ai " + selector + " " + std::to_string(ttl_ms);
            if (!label.empty()) {
                wire.push_back(' ');
                wire += label;
            }
            wire.push_back('\n');
            (void)::send(fd, wire.data(), wire.size(), MSG_NOSIGNAL);
        }
        ::close(fd);
    } catch (...) {
    }
}

} // namespace prism::mcp
