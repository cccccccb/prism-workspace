#include "wm_status_client.hpp"

#include "prism/svc/transport.hpp"

#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <vector>

namespace prism::shell_plugins {

namespace {

struct WmThemeDto {
    std::string id;
    std::string color_scheme;
};

struct WmMotionDto {
    std::string id;
};

struct WmWorkspaceDto {
    std::string name;
};

struct WmWindowDto {
    std::uint64_t id{0};
};

struct WmStatusDto {
    bool ai_active{false};
    std::string ai_activity_label;
    WmThemeDto theme;
    WmMotionDto motion;
    std::vector<WmWorkspaceDto> workspaces;
    std::vector<WmWindowDto> windows;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmThemeDto, id, color_scheme)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmMotionDto, id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmWorkspaceDto, name)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmWindowDto, id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmStatusDto, ai_active, ai_activity_label, theme,
                                                motion, workspaces, windows)

std::filesystem::path ResolveWmIpcSocket()
{
    if (const char *env = std::getenv("PRISMSOCK"); env && *env != '\0') {
        return std::filesystem::path(env);
    }
    if (const char *xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg != '\0') {
        return std::filesystem::path(xdg) / "prism-ipc.sock";
    }
    return {};
}

} // namespace

WmStatusSnapshot QueryWmStatus()
{
    WmStatusSnapshot out;
    const std::filesystem::path sock_path = ResolveWmIpcSocket();
    if (sock_path.empty()) {
        return out;
    }

    const std::string path_str = sock_path.string();
    sockaddr_un addr{};
    if (path_str.size() >= sizeof(addr.sun_path)) {
        return out;
    }

    svc::ScopedFd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (!fd) {
        return out;
    }

    timeval tv{};
    tv.tv_usec = 80000;
    ::setsockopt(fd.Get(), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd.Get(), SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path_str.c_str(), path_str.size() + 1U);
    if (::connect(fd.Get(), reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0) {
        return out;
    }

    constexpr std::string_view kCmd = "status\n";
    if (::send(fd.Get(), kCmd.data(), kCmd.size(), MSG_NOSIGNAL) !=
        static_cast<ssize_t>(kCmd.size())) {
        return out;
    }

    std::string raw;
    std::array<char, 4096> buf{};
    while (raw.size() < 262144U) {
        const ssize_t n = ::recv(fd.Get(), buf.data(), buf.size(), 0);
        if (n <= 0) {
            break;
        }
        raw.append(buf.data(), static_cast<std::size_t>(n));
        if (raw.find('\n') != std::string::npos) {
            break;
        }
    }

    if (raw.empty()) {
        return out;
    }

    try {
        const auto parsed = nlohmann::json::parse(raw);
        const auto dto = parsed.get<WmStatusDto>();
        out.connected = true;
        out.ai_active = dto.ai_active;
        out.ai_activity_label = dto.ai_activity_label;
        out.theme_id = dto.theme.id;
        out.color_scheme = dto.theme.color_scheme;
        out.motion_id = dto.motion.id;
        out.window_count = static_cast<std::uint32_t>(dto.windows.size());
        out.workspace_count = static_cast<std::uint32_t>(dto.workspaces.size());
    } catch (...) {
    }

    return out;
}

} // namespace prism::shell_plugins
