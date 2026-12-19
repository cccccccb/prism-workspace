#include "mcp_protocol.hpp"

#include "prism/lumen/host_inspect.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace prism::mcp {

namespace {

constexpr std::size_t kMaxInspectResponseBytes = 2U * 1024U * 1024U;
constexpr std::size_t kMaxInspectCandidates = 32U;
constexpr int kInspectProbeTimeoutMs = 200;
constexpr int kInspectListTotalTimeoutMs = 500;
constexpr int kInspectCallTimeoutMs = 1500;
constexpr int kHotReloadCallTimeoutMs = 3000;

using Clock = std::chrono::steady_clock;

static int RemainingMs(Clock::time_point deadline) noexcept
{
    const auto now = Clock::now();
    if (now >= deadline) {
        return 0;
    }

    const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::max<std::int64_t>(1, diff));
}

static bool WaitFdReady(int fd, short events, Clock::time_point deadline, std::string *diagnostic)
{
    while (true) {
        const int timeout_ms = RemainingMs(deadline);
        if (timeout_ms <= 0) {
            if (diagnostic) {
                *diagnostic = "Timed out communicating with prism-app-host inspect socket";
            }
            return false;
        }

        pollfd pfd{fd, events, 0};
        const int rc = ::poll(&pfd, 1, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (diagnostic) {
                *diagnostic =
                    "poll() failed on host inspect socket: " + std::string(std::strerror(errno));
            }
            return false;
        }

        if (rc == 0) {
            if (diagnostic) {
                *diagnostic = "Timed out communicating with prism-app-host inspect socket";
            }
            return false;
        }

        if ((pfd.revents & (POLLERR | POLLNVAL)) != 0) {
            if (diagnostic) {
                *diagnostic = "Host inspect socket closed with error";
            }
            return false;
        }

        return true;
    }
}

static bool ConnectNonBlocking(int fd, const struct sockaddr_un &addr, Clock::time_point deadline,
                               std::string_view sock_str, std::string *diagnostic)
{
    if (::connect(fd, reinterpret_cast<const struct sockaddr *>(&addr), sizeof(addr)) == 0) {
        return true;
    }

    if (errno != EINPROGRESS) {
        if (diagnostic) {
            *diagnostic = "Cannot connect to app inspect socket '" + std::string(sock_str) +
                          "': " + std::strerror(errno);
        }
        return false;
    }

    if (!WaitFdReady(fd, POLLOUT, deadline, diagnostic)) {
        return false;
    }

    int sock_err = 0;
    socklen_t err_len = sizeof(sock_err);
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &sock_err, &err_len) != 0 || sock_err != 0) {
        if (diagnostic) {
            *diagnostic = "Cannot connect to app inspect socket '" + std::string(sock_str) +
                          "': " + std::strerror(sock_err != 0 ? sock_err : errno);
        }
        return false;
    }

    return true;
}

static bool SendAllBounded(int fd, std::string_view payload, Clock::time_point deadline,
                           std::string *diagnostic)
{
    std::size_t sent = 0;
    while (sent < payload.size()) {
        if (!WaitFdReady(fd, POLLOUT, deadline, diagnostic)) {
            return false;
        }

        const ssize_t n =
            ::send(fd, payload.data() + sent, payload.size() - sent, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (diagnostic) {
                *diagnostic = "Failed to send inspect request to prism-app-host";
            }
            return false;
        }

        if (n == 0) {
            if (diagnostic) {
                *diagnostic = "Host inspect peer closed during send";
            }
            return false;
        }

        sent += static_cast<std::size_t>(n);
    }

    return true;
}

static bool ReadLineBounded(int fd, Clock::time_point deadline, std::string &out,
                            std::string *diagnostic)
{
    out.clear();
    char buf[4096];

    while (true) {
        if (!WaitFdReady(fd, POLLIN, deadline, diagnostic)) {
            return false;
        }

        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (diagnostic) {
                *diagnostic =
                    "Failed reading host inspect reply: " + std::string(std::strerror(errno));
            }
            return false;
        }

        if (n == 0) {
            break;
        }

        if (out.size() + static_cast<std::size_t>(n) > kMaxInspectResponseBytes) {
            if (diagnostic) {
                *diagnostic = "Host inspect reply exceeded 2 MiB safety cap";
            }
            return false;
        }

        out.append(buf, static_cast<std::size_t>(n));
        if (const std::size_t nl = out.find('\n'); nl != std::string::npos) {
            out.resize(nl);
            break;
        }
    }

    return !out.empty();
}

static bool CompareRunningAppsById(const RunningAppSummaryDto &a,
                                   const RunningAppSummaryDto &b) noexcept
{
    return a.instance_id < b.instance_id;
}

} // namespace

bool PrismBridge::SendHostInspectRequest(const std::filesystem::path &socket_path,
                                         const lumen::HostInspectRequestDto &req,
                                         lumen::HostInspectReplyDto &reply, int total_timeout_ms,
                                         std::string *diagnostic)
{
    const std::string sock_str = socket_path.string();
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (diagnostic) {
            *diagnostic = "Failed to create AF_UNIX socket: " + std::string(std::strerror(errno));
        }
        return false;
    }

    svc::ScopedFd guard(fd);
    const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(total_timeout_ms);

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (sock_str.size() >= sizeof(addr.sun_path)) {
        if (diagnostic) {
            *diagnostic = "Host inspect socket path exceeds UNIX_PATH_MAX";
        }
        return false;
    }
    std::memcpy(addr.sun_path, sock_str.c_str(), sock_str.size() + 1U);

    if (!ConnectNonBlocking(fd, addr, deadline, sock_str, diagnostic)) {
        return false;
    }

    const std::string payload = nlohmann::json(req).dump() + "\n";
    if (!SendAllBounded(fd, payload, deadline, diagnostic)) {
        return false;
    }

    std::string response;
    if (!ReadLineBounded(fd, deadline, response, diagnostic)) {
        if (diagnostic && diagnostic->empty()) {
            *diagnostic = "Empty reply from prism-app-host inspect socket";
        }
        return false;
    }

    const auto parsed = nlohmann::json::parse(response, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        if (diagnostic) {
            *diagnostic = "Invalid JSON response from prism-app-host inspect socket";
        }
        return false;
    }

    try {
        reply = parsed.get<lumen::HostInspectReplyDto>();
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }

    return true;
}

std::optional<std::filesystem::path> PrismBridge::ResolveAppInspectSocket(
    std::optional<std::uint64_t> instance_id, std::string_view app_id,
    lumen::HostInspectReplyDto *cached_snapshot, std::string *diagnostic)
{
    if (instance_id && *instance_id != 0) {
        const auto direct = lumen::HostInspectSocketPath(*instance_id, config_.inspect_dir);
        std::error_code ec;
        if (!std::filesystem::exists(direct, ec)) {
            if (diagnostic) {
                *diagnostic =
                    "No active inspect socket for instance_id=" + std::to_string(*instance_id);
            }
            return std::nullopt;
        }
        return direct;
    }

    const std::filesystem::path dir = lumen::ResolveHostInspectDir(config_.inspect_dir);
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        if (diagnostic) {
            *diagnostic = "No running Lumen app inspect directory found at '" + dir.string() + "'";
        }
        return std::nullopt;
    }

    std::vector<std::filesystem::path> candidates;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with(PRISM_HOST_INSPECT_SOCK_PREFIX) &&
            name.ends_with(PRISM_HOST_INSPECT_SOCK_SUFFIX)) {
            candidates.push_back(entry.path());
            if (candidates.size() >= kMaxInspectCandidates) {
                break;
            }
        }
    }
    std::sort(candidates.begin(), candidates.end());

    lumen::HostInspectRequestDto probe;
    probe.op = std::string(lumen::HostInspectOpName(lumen::HostInspectOp::Inspect));

    std::optional<std::filesystem::path> best_path;
    lumen::HostInspectReplyDto best_snap;

    for (const auto &candidate : candidates) {
        lumen::HostInspectReplyDto snap;
        if (!SendHostInspectRequest(candidate, probe, snap, kInspectProbeTimeoutMs, nullptr) ||
            !snap.ok) {
            continue;
        }

        if (!app_id.empty() && snap.app_id != app_id) {
            continue;
        }

        if (!best_path || snap.instance_id >= best_snap.instance_id) {
            best_path = candidate;
            best_snap = std::move(snap);
        }
    }

    if (!best_path) {
        if (diagnostic) {
            *diagnostic = app_id.empty() ? "No running inspectable Lumen app instances found"
                                         : ("No running inspectable instance found for app_id '" +
                                            std::string(app_id) + "'");
        }
        return std::nullopt;
    }

    if (cached_snapshot) {
        *cached_snapshot = std::move(best_snap);
    }

    return best_path;
}

AppInspectOutcome PrismBridge::InspectAppUi(std::optional<std::uint64_t> instance_id,
                                            std::string_view app_id)
{
    AppInspectOutcome outcome;
    lumen::HostInspectReplyDto cached;
    std::string diag;
    const auto socket_path = ResolveAppInspectSocket(instance_id, app_id, &cached, &diag);
    if (!socket_path) {
        outcome.error = std::move(diag);
        return outcome;
    }

    if (cached.ok) {
        outcome.ok = true;
        outcome.host_reachable = true;
        outcome.snapshot = std::move(cached);
        return outcome;
    }

    lumen::HostInspectRequestDto req;
    req.op = std::string(lumen::HostInspectOpName(lumen::HostInspectOp::Inspect));

    lumen::HostInspectReplyDto reply;
    if (!SendHostInspectRequest(*socket_path, req, reply, kInspectCallTimeoutMs, &diag)) {
        outcome.error = std::move(diag);
        return outcome;
    }

    outcome.host_reachable = true;
    outcome.ok = reply.ok;
    outcome.error = reply.error;
    outcome.snapshot = std::move(reply);
    return outcome;
}

AppActionOutcome PrismBridge::InvokeAppAction(std::optional<std::uint64_t> instance_id,
                                              std::string_view app_id, std::string_view action_name,
                                              const std::vector<lumen::HostActionArgDto> &args)
{
    AppActionOutcome outcome;
    lumen::HostInspectReplyDto before;
    std::string diag;
    const auto socket_path = ResolveAppInspectSocket(instance_id, app_id, &before, &diag);
    if (!socket_path) {
        outcome.error = std::move(diag);
        return outcome;
    }

    if (!before.ok) {
        lumen::HostInspectRequestDto probe;
        probe.op = std::string(lumen::HostInspectOpName(lumen::HostInspectOp::Inspect));
        if (!SendHostInspectRequest(*socket_path, probe, before, kInspectCallTimeoutMs, &diag)) {
            outcome.error = std::move(diag);
            return outcome;
        }
    }

    outcome.host_reachable = true;
    outcome.before_revision = before.state_revision;

    lumen::HostInspectRequestDto invoke_req;
    invoke_req.op = std::string(lumen::HostInspectOpName(lumen::HostInspectOp::InvokeAction));
    invoke_req.action_name = std::string(action_name);
    invoke_req.args = args;

    lumen::HostInspectReplyDto reply;
    if (!SendHostInspectRequest(*socket_path, invoke_req, reply, kInspectCallTimeoutMs, &diag)) {
        outcome.host_reachable = false;
        outcome.error = std::move(diag);
        return outcome;
    }

    outcome.ok = reply.ok;
    outcome.error = reply.error;
    outcome.snapshot = std::move(reply);
    return outcome;
}

HotReloadOutcome PrismBridge::HotReloadAppUi(std::optional<std::uint64_t> instance_id,
                                             std::string_view app_id, std::string_view source,
                                             std::string_view uri, std::string_view file_path)
{
    HotReloadOutcome outcome;
    lumen::HostInspectReplyDto before;
    std::string diag;
    const auto socket_path = ResolveAppInspectSocket(instance_id, app_id, &before, &diag);
    if (!socket_path) {
        outcome.error = std::move(diag);
        return outcome;
    }

    if (!before.ok) {
        lumen::HostInspectRequestDto probe;
        probe.op = std::string(lumen::HostInspectOpName(lumen::HostInspectOp::Inspect));
        if (!SendHostInspectRequest(*socket_path, probe, before, kInspectCallTimeoutMs, &diag)) {
            outcome.error = std::move(diag);
            return outcome;
        }
    }

    outcome.host_reachable = true;
    outcome.before_ir_generation = before.ir_generation;

    lumen::HostInspectRequestDto reload_req;
    reload_req.op = std::string(lumen::HostInspectOpName(lumen::HostInspectOp::HotReload));
    reload_req.source = std::string(source);
    reload_req.uri = std::string(uri);
    reload_req.file_path = std::string(file_path);

    lumen::HostInspectReplyDto reply;
    if (!SendHostInspectRequest(*socket_path, reload_req, reply, kHotReloadCallTimeoutMs, &diag)) {
        outcome.host_reachable = false;
        outcome.error = std::move(diag);
        return outcome;
    }

    outcome.ok = reply.ok;
    outcome.error = reply.error;
    outcome.snapshot = std::move(reply);
    return outcome;
}

std::vector<RunningAppSummaryDto> PrismBridge::ListInspectableApps()
{
    std::vector<RunningAppSummaryDto> result;
    const std::filesystem::path dir = lumen::ResolveHostInspectDir(config_.inspect_dir);
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return result;
    }

    std::vector<std::filesystem::path> candidates;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with(PRISM_HOST_INSPECT_SOCK_PREFIX) &&
            name.ends_with(PRISM_HOST_INSPECT_SOCK_SUFFIX)) {
            candidates.push_back(entry.path());
            if (candidates.size() >= kMaxInspectCandidates) {
                break;
            }
        }
    }
    std::sort(candidates.begin(), candidates.end());

    const Clock::time_point total_deadline =
        Clock::now() + std::chrono::milliseconds(kInspectListTotalTimeoutMs);

    lumen::HostInspectRequestDto probe;
    probe.op = std::string(lumen::HostInspectOpName(lumen::HostInspectOp::Inspect));

    for (const auto &candidate : candidates) {
        const int rem = RemainingMs(total_deadline);
        if (rem <= 0) {
            break;
        }

        const int budget_ms = std::min(kInspectProbeTimeoutMs, rem);
        lumen::HostInspectReplyDto snap;
        if (!SendHostInspectRequest(candidate, probe, snap, budget_ms, nullptr) || !snap.ok) {
            continue;
        }

        RunningAppSummaryDto summary;
        summary.instance_id = snap.instance_id;
        summary.app_id = std::move(snap.app_id);
        summary.app_name = std::move(snap.app_name);
        summary.pid = snap.pid;
        summary.ir_generation = snap.ir_generation;
        summary.state_revision = snap.state_revision;
        summary.slot_count = snap.slots.size();
        summary.action_count = snap.actions.size();
        summary.semantic_node_count = snap.semantic_nodes.size();
        result.push_back(std::move(summary));
    }

    std::sort(result.begin(), result.end(), CompareRunningAppsById);
    return result;
}

} // namespace prism::mcp
