#include "wm_bridge.hpp"

#include "prism/capture/capture_contract.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace prism::topbar {

namespace {

constexpr const char *kEnvWmSocket = "PRISMSOCK";
constexpr const char *kEnvRuntimeDir = "XDG_RUNTIME_DIR";
constexpr std::string_view kDefaultWmSocket = "prism-ipc.sock";
constexpr int kWmIpcTimeoutMs = 45;
constexpr int kCaptureTimeoutMs = 1500;
constexpr std::size_t kMaxReplyBytes = 16U * 1024U;

using Clock = std::chrono::steady_clock;

class ScopedFd {
public:
    explicit ScopedFd(int fd) noexcept : fd_(fd)
    {
    }

    ~ScopedFd()
    {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }

    ScopedFd(const ScopedFd &) = delete;
    ScopedFd &operator=(const ScopedFd &) = delete;

    int Get() const noexcept
    {
        return fd_;
    }

private:
    int fd_{-1};
};

struct PresetSpec {
    WmPreset preset;
    std::uint32_t code;
    std::string_view token;
    std::string_view display;
};

constexpr std::array<PresetSpec, 5> kPresetSpecs = {{
    {WmPreset::AutoBsp, 0, "auto_bsp", "Auto BSP"},
    {WmPreset::MasterStack, 1, "master_stack", "Master"},
    {WmPreset::Columns, 2, "columns", "Columns"},
    {WmPreset::Rows, 3, "rows", "Rows"},
    {WmPreset::Grid, 4, "grid", "Grid"},
}};

struct DropZoneSpec {
    BlueprintDropZone zone;
    std::string_view token;
};

constexpr std::array<DropZoneSpec, 5> kDropZoneSpecs = {{
    {BlueprintDropZone::Center, "center"},
    {BlueprintDropZone::Left, "left"},
    {BlueprintDropZone::Right, "right"},
    {BlueprintDropZone::Up, "up"},
    {BlueprintDropZone::Down, "down"},
}};

std::string ResolveWmSocketPath()
{
    if (const char *explicit_path = std::getenv(kEnvWmSocket);
        explicit_path && explicit_path[0] != '\0') {
        return explicit_path;
    }

    const char *runtime_dir = std::getenv(kEnvRuntimeDir);
    if (!runtime_dir || runtime_dir[0] == '\0') {
        return {};
    }

    return (std::filesystem::path(runtime_dir) / kDefaultWmSocket).string();
}

std::string ResolveCaptureSocketPath()
{
    if (const char *explicit_path = std::getenv(PRISM_CAPTURE_ENV_SOCKET);
        explicit_path && explicit_path[0] != '\0') {
        return explicit_path;
    }

    const char *runtime_dir = std::getenv(PRISM_CAPTURE_ENV_XDG_RUNTIME_DIR);
    if (!runtime_dir || runtime_dir[0] == '\0') {
        return {};
    }

    return (std::filesystem::path(runtime_dir) / PRISM_CAPTURE_SOCK_SUBDIR /
            PRISM_CAPTURE_SOCK_NAME)
        .string();
}

int RemainingMs(Clock::time_point deadline) noexcept
{
    const auto now = Clock::now();
    if (now >= deadline) {
        return 0;
    }

    const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::max<std::int64_t>(1, diff));
}

bool WaitFd(int fd, short events, Clock::time_point deadline) noexcept
{
    while (true) {
        const int timeout_ms = RemainingMs(deadline);
        if (timeout_ms <= 0) {
            return false;
        }

        pollfd pfd{fd, events, 0};
        const int rc = ::poll(&pfd, 1, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (rc == 0 || (pfd.revents & (POLLERR | POLLNVAL)) != 0) {
            return false;
        }
        return true;
    }
}

int ConnectUnixBounded(std::string_view socket_path, Clock::time_point deadline) noexcept
{
    if (socket_path.empty() || socket_path.size() >= sizeof(sockaddr_un::sun_path)) {
        return -1;
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, socket_path.data(), socket_path.size());

    if (::connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) == 0) {
        return fd;
    }
    if (errno != EINPROGRESS) {
        ::close(fd);
        return -1;
    }

    if (!WaitFd(fd, POLLOUT, deadline)) {
        ::close(fd);
        return -1;
    }

    int so_error = 0;
    socklen_t len = sizeof(so_error);
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_error, &len) != 0 || so_error != 0) {
        ::close(fd);
        return -1;
    }

    return fd;
}

bool WriteAllBounded(int fd, std::string_view data, Clock::time_point deadline) noexcept
{
    std::size_t written = 0;
    while (written < data.size()) {
        const ssize_t n = ::send(fd, data.data() + written, data.size() - written, MSG_NOSIGNAL);
        if (n > 0) {
            written += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!WaitFd(fd, POLLOUT, deadline)) {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

bool ReadLineBounded(int fd, std::string &out, Clock::time_point deadline)
{
    out.clear();
    char buf[512];
    while (out.size() < kMaxReplyBytes) {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n > 0) {
            out.append(buf, static_cast<std::size_t>(n));
            if (out.find('\n') != std::string::npos) {
                return true;
            }
            continue;
        }
        if (n == 0) {
            return !out.empty();
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (!WaitFd(fd, POLLIN, deadline)) {
                return !out.empty();
            }
            continue;
        }
        return false;
    }
    return !out.empty();
}

std::string_view DropZoneToken(BlueprintDropZone zone) noexcept
{
    for (const auto &entry : kDropZoneSpecs) {
        if (entry.zone == zone) {
            return entry.token;
        }
    }
    return "center";
}

bool ReplyStatusOk(std::string_view reply) noexcept
{
    const auto parsed = nlohmann::json::parse(reply.begin(), reply.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return false;
    }
    const auto it = parsed.find("status");
    return it != parsed.end() && it->is_string() && *it == "ok";
}

} // namespace

std::string_view WmBridge::PresetToken(WmPreset preset) noexcept
{
    for (const auto &spec : kPresetSpecs) {
        if (spec.preset == preset) {
            return spec.token;
        }
    }
    return "auto_bsp";
}

std::string_view WmBridge::PresetDisplayName(WmPreset preset) noexcept
{
    for (const auto &spec : kPresetSpecs) {
        if (spec.preset == preset) {
            return spec.display;
        }
    }
    return "Auto BSP";
}

WmPreset WmBridge::ParsePresetToken(std::string_view token) noexcept
{
    for (const auto &spec : kPresetSpecs) {
        if (spec.token == token) {
            return spec.preset;
        }
    }
    return WmPreset::AutoBsp;
}

WmPreset WmBridge::PresetFromCode(std::uint32_t code) noexcept
{
    for (const auto &spec : kPresetSpecs) {
        if (spec.code == code) {
            return spec.preset;
        }
    }
    return WmPreset::AutoBsp;
}

bool WmBridge::SendWmCommand(std::string_view command_line) const
{
    const std::string sock_path = ResolveWmSocketPath();
    if (sock_path.empty()) {
        return false;
    }

    const auto deadline = Clock::now() + std::chrono::milliseconds(kWmIpcTimeoutMs);
    ScopedFd fd(ConnectUnixBounded(sock_path, deadline));
    if (fd.Get() < 0) {
        return false;
    }

    std::string wire(command_line);
    wire.push_back('\n');
    if (!WriteAllBounded(fd.Get(), wire, deadline)) {
        return false;
    }

    std::string reply;
    if (!ReadLineBounded(fd.Get(), reply, deadline)) {
        return false;
    }

    return ReplyStatusOk(reply);
}

bool WmBridge::ApplyPreset(WmPreset preset) const
{
    return SendWmCommand("preset " + std::string(PresetToken(preset)));
}

bool WmBridge::Equalize() const
{
    return SendWmCommand("equalize");
}

bool WmBridge::FocusNode(std::uint64_t node_id) const
{
    if (!node_id) {
        return false;
    }
    return SendWmCommand("focus node:" + std::to_string(node_id));
}

bool WmBridge::FlipAxis(std::uint64_t parent_node_id) const
{
    if (!parent_node_id) {
        return SendWmCommand("flip_axis");
    }
    return SendWmCommand("flip_axis " + std::to_string(parent_node_id));
}

bool WmBridge::MoveNode(std::uint64_t source_node_id, std::uint64_t target_node_id,
                        BlueprintDropZone zone) const
{
    if (!source_node_id || !target_node_id || source_node_id == target_node_id) {
        return false;
    }
    return SendWmCommand("move_node " + std::to_string(source_node_id) + " " +
                         std::to_string(target_node_id) + " " + std::string(DropZoneToken(zone)));
}

bool WmBridge::SetBoundaryRatio(std::uint64_t boundary_id, double ratio) const
{
    if (!boundary_id || !std::isfinite(ratio)) {
        return false;
    }

    const double clamped = std::clamp(ratio, 0.15, 0.85);
    char ratio_buf[32]{};
    std::snprintf(ratio_buf, sizeof(ratio_buf), "%.4f", clamped);
    return SendWmCommand("set_boundary_ratio " + std::to_string(boundary_id) + " " + ratio_buf);
}

bool WmBridge::HighlightBlueprint(std::uint64_t node_id, bool dragging) const
{
    if (!node_id) {
        return ClearBlueprintHighlight(dragging);
    }

    const std::string_view channel = dragging ? "drag" : "blueprint";
    return SendWmCommand("highlight " + std::string(channel) + " node:" + std::to_string(node_id));
}

bool WmBridge::ClearBlueprintHighlight(bool dragging) const
{
    const std::string_view channel = dragging ? "drag" : "blueprint";
    return SendWmCommand("highlight " + std::string(channel) + " clear");
}

bool WmBridge::SwitchWorkspace(std::string_view name) const
{
    if (name.empty()) {
        return false;
    }
    return SendWmCommand("workspace " + std::string(name));
}

ScreenshotFeedback WmBridge::CaptureScreenshot() const
{
    const std::string sock_path = ResolveCaptureSocketPath();
    if (sock_path.empty()) {
        return {false, "Capture service offline"};
    }

    const auto deadline = Clock::now() + std::chrono::milliseconds(kCaptureTimeoutMs);
    ScopedFd fd(ConnectUnixBounded(sock_path, deadline));
    if (fd.Get() < 0) {
        return {false, "Capture service unavailable"};
    }

    capture::CaptureRequestDto req;
    req.op = PRISM_CAPTURE_OP_CAPTURE;
    req.delivery = PRISM_CAPTURE_DELIVERY_FILE;
    req.format = PRISM_CAPTURE_FORMAT_AUTO;
    req.overlay_cursor = true;

    std::string payload = nlohmann::json(req).dump();
    payload.push_back('\n');
    if (!WriteAllBounded(fd.Get(), payload, deadline)) {
        return {false, "Capture request failed"};
    }

    std::string raw_reply;
    if (!ReadLineBounded(fd.Get(), raw_reply, deadline)) {
        return {false, "Capture timed out"};
    }

    const auto parsed = nlohmann::json::parse(raw_reply.begin(), raw_reply.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return {false, "Invalid capture reply"};
    }

    capture::CaptureReplyDto reply;
    try {
        reply = parsed.get<capture::CaptureReplyDto>();
    } catch (...) {
        return {false, "Malformed capture reply"};
    }

    if (!reply.ok) {
        return {false, reply.error.empty() ? "Capture failed" : reply.error};
    }

    const std::string filename = reply.file_path.empty()
                                     ? std::string("captured")
                                     : std::filesystem::path(reply.file_path).filename().string();
    return {true, "Saved " + filename};
}

} // namespace prism::topbar
