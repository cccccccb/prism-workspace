#include "prism/lumen/host_inspect.hpp"
#include "prism/mcp/ai_presence.hpp"
#include "prism/mcp/provider_abi.h"
#include "prism/mcp/provider_dto.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kProviderId = "app_host";
constexpr std::string_view kToolInspectAppUi = "prism_inspect_app_ui";
constexpr std::string_view kToolInvokeAppAction = "prism_invoke_app_action";
constexpr std::string_view kToolLumenHotReload = "prism_lumen_hot_reload";
constexpr std::string_view kDefaultLumenUri = "<mcp>";
constexpr std::string_view kErrInvalidArgument = "invalid_argument";
constexpr std::string_view kErrAppInspectUnavailable = "app_inspect_unavailable";
constexpr std::string_view kErrActionFailed = "action_failed";
constexpr std::string_view kErrHotReloadFailed = "hot_reload_failed";
constexpr std::string_view kErrUnknownTool = "unknown_tool";

constexpr std::size_t kMaxInspectResponseBytes = 2U * 1024U * 1024U;
constexpr std::size_t kMaxInspectCandidates = 32U;
constexpr int kInspectProbeTimeoutMs = 200;
constexpr int kInspectListTotalTimeoutMs = 500;
constexpr int kInspectCallTimeoutMs = 1500;
constexpr int kHotReloadCallTimeoutMs = 3000;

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

private:
    int fd_{-1};
};

struct RunningAppSummaryDto {
    std::uint64_t instance_id{0};
    std::string app_id;
    std::uint64_t ir_generation{0};
    std::uint64_t state_revision{0};
    std::size_t node_count{0};
    std::size_t action_count{0};
};

struct InvokeAppActionResultDto {
    std::string app_id;
    std::uint64_t instance_id{0};
    std::string action;
    std::uint64_t before_revision{0};
    std::uint64_t after_revision{0};
    bool state_changed{false};
    prism::lumen::HostInspectReplyDto snapshot;
};

struct LumenHotReloadResultDto {
    std::string app_id;
    std::uint64_t instance_id{0};
    std::uint64_t before_ir_generation{0};
    std::uint64_t after_ir_generation{0};
    bool reloaded{false};
    prism::lumen::HostInspectReplyDto snapshot;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(RunningAppSummaryDto, instance_id, app_id, ir_generation,
                                   state_revision, node_count, action_count)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(InvokeAppActionResultDto, app_id, instance_id, action,
                                   before_revision, after_revision, state_changed, snapshot)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LumenHotReloadResultDto, app_id, instance_id,
                                   before_ir_generation, after_ir_generation, reloaded, snapshot)

int RemainingMs(Clock::time_point deadline) noexcept
{
    const auto now = Clock::now();
    if (now >= deadline) {
        return 0;
    }

    const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::max<std::int64_t>(1, diff));
}

bool WaitFdReady(int fd, short events, Clock::time_point deadline, std::string *diagnostic)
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

bool ConnectNonBlocking(int fd, const struct sockaddr_un &addr, Clock::time_point deadline,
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

bool SendAllBounded(int fd, std::string_view payload, Clock::time_point deadline,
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

bool ReadLineBounded(int fd, Clock::time_point deadline, std::string &out, std::string *diagnostic)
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

bool SendHostInspectRequest(const std::filesystem::path &socket_path,
                            const prism::lumen::HostInspectRequestDto &req,
                            prism::lumen::HostInspectReplyDto &reply, int total_timeout_ms,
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

    ScopedFd guard(fd);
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
        reply = parsed.get<prism::lumen::HostInspectReplyDto>();
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }

    return true;
}

bool ParseWireActionArgs(const nlohmann::json &args,
                         std::vector<prism::lumen::HostActionArgDto> &out, std::string &error)
{
    out.clear();
    if (!args.is_object() || !args.contains("args")) {
        return true;
    }

    const auto &raw = args.at("args");
    if (!raw.is_array()) {
        error = "Parameter 'args' must be a JSON array of string, number, or boolean values";
        return false;
    }

    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const auto &elem = raw[i];
        prism::lumen::HostActionArgDto item;
        if (elem.is_string()) {
            item.kind =
                std::string(prism::lumen::HostArgKindName(prism::lumen::HostArgKind::String));
            item.string_value = elem.get<std::string>();
        } else if (elem.is_boolean()) {
            item.kind = std::string(prism::lumen::HostArgKindName(prism::lumen::HostArgKind::Bool));
            item.bool_value = elem.get<bool>();
        } else if (elem.is_number()) {
            item.kind =
                std::string(prism::lumen::HostArgKindName(prism::lumen::HostArgKind::Number));
            item.number_value = elem.get<double>();
        } else {
            error = "Unsupported element type at args[" + std::to_string(i) +
                    "]; expected string, number, or boolean";
            return false;
        }
        out.push_back(std::move(item));
    }

    return true;
}

bool CompareRunningAppsById(const RunningAppSummaryDto &a, const RunningAppSummaryDto &b) noexcept
{
    return a.instance_id < b.instance_id;
}

class AppHostMcpProvider {
public:
    explicit AppHostMcpProvider(const nlohmann::json &config)
    {
        if (const auto dir = prism::mcp::GetJsonString(config, prism::mcp::kConfigKeyInspectDir)) {
            inspect_dir_ = *dir;
        }
    }

    prism::mcp::ProviderInvokeReplyDto Invoke(std::string_view tool_name,
                                              const nlohmann::json &args) const
    {
        if (tool_name == kToolInspectAppUi) {
            return InspectAppUi(args);
        }
        if (tool_name == kToolInvokeAppAction) {
            return InvokeAppAction(args);
        }
        if (tool_name == kToolLumenHotReload) {
            return HotReloadAppUi(args);
        }

        return prism::mcp::MakeProviderError(std::string(kErrUnknownTool), std::string(tool_name));
    }

    prism::mcp::ProviderOverviewReplyDto Overview() const
    {
        const auto running = ListInspectableApps();
        prism::mcp::ProviderOverviewReplyDto reply;
        reply.ok = true;
        reply.fragment = {{"running_apps", nlohmann::json(running)}};
        reply.summary_vars = {{"running_app_count", std::to_string(running.size())}};
        return reply;
    }

private:
    std::vector<std::filesystem::path> DiscoverCandidates() const
    {
        std::vector<std::filesystem::path> candidates;
        const std::filesystem::path dir = prism::lumen::ResolveHostInspectDir(inspect_dir_);
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            return candidates;
        }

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
        return candidates;
    }

    std::optional<std::filesystem::path> ResolveSocket(std::optional<std::uint64_t> instance_id,
                                                       std::string_view app_id,
                                                       prism::lumen::HostInspectReplyDto *cached,
                                                       std::string *diagnostic) const
    {
        if (instance_id && *instance_id != 0) {
            const auto direct = prism::lumen::HostInspectSocketPath(*instance_id, inspect_dir_);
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

        const auto candidates = DiscoverCandidates();
        if (candidates.empty()) {
            if (diagnostic) {
                *diagnostic = "No running inspectable Lumen app instances found";
            }
            return std::nullopt;
        }

        prism::lumen::HostInspectRequestDto probe;
        probe.op =
            std::string(prism::lumen::HostInspectOpName(prism::lumen::HostInspectOp::Inspect));

        std::optional<std::filesystem::path> best_path;
        prism::lumen::HostInspectReplyDto best_snap;
        for (const auto &candidate : candidates) {
            prism::lumen::HostInspectReplyDto snap;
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
                *diagnostic = app_id.empty()
                                  ? "No running inspectable Lumen app instances found"
                                  : ("No running inspectable instance found for app_id '" +
                                     std::string(app_id) + "'");
            }
            return std::nullopt;
        }

        if (cached) {
            *cached = std::move(best_snap);
        }
        return best_path;
    }

    std::vector<RunningAppSummaryDto> ListInspectableApps() const
    {
        std::vector<RunningAppSummaryDto> result;
        const auto candidates = DiscoverCandidates();
        if (candidates.empty()) {
            return result;
        }

        prism::lumen::HostInspectRequestDto probe;
        probe.op =
            std::string(prism::lumen::HostInspectOpName(prism::lumen::HostInspectOp::Inspect));
        const Clock::time_point budget =
            Clock::now() + std::chrono::milliseconds(kInspectListTotalTimeoutMs);

        for (const auto &candidate : candidates) {
            const int rem = RemainingMs(budget);
            if (rem <= 0) {
                break;
            }

            prism::lumen::HostInspectReplyDto snap;
            const int timeout_ms = std::min(kInspectProbeTimeoutMs, rem);
            if (!SendHostInspectRequest(candidate, probe, snap, timeout_ms, nullptr) || !snap.ok) {
                continue;
            }
            result.push_back({snap.instance_id, snap.app_id, snap.ir_generation,
                              snap.state_revision, snap.semantic_nodes.size(),
                              snap.actions.size()});
        }

        std::sort(result.begin(), result.end(), CompareRunningAppsById);
        return result;
    }

    prism::mcp::ProviderInvokeReplyDto InspectAppUi(const nlohmann::json &args) const
    {
        const auto instance_id = prism::mcp::GetJsonU64(args, "instance_id");
        const std::string app_id = prism::mcp::GetJsonString(args, "app_id").value_or("");
        if (!instance_id && app_id.empty()) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Provide either 'instance_id' or 'app_id'");
        }

        prism::lumen::HostInspectReplyDto snap;
        std::string diag;
        const auto sock = ResolveSocket(instance_id, app_id, &snap, &diag);
        if (!sock) {
            return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                 std::move(diag));
        }

        if (!snap.ok) {
            prism::lumen::HostInspectRequestDto req;
            req.op =
                std::string(prism::lumen::HostInspectOpName(prism::lumen::HostInspectOp::Inspect));
            if (!SendHostInspectRequest(*sock, req, snap, kInspectCallTimeoutMs, &diag) ||
                !snap.ok) {
                return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                     diag.empty() ? snap.error : std::move(diag));
            }
        }

        prism::mcp::TemplateVars vars = {
            {"app_id", snap.app_id},
            {"instance_id", std::to_string(snap.instance_id)},
            {"node_count", std::to_string(snap.semantic_nodes.size())},
            {"slot_count", std::to_string(snap.slots.size())},
            {"action_count", std::to_string(snap.actions.size())},
            {"state_revision", std::to_string(snap.state_revision)},
        };
        return prism::mcp::MakeProviderOk(nlohmann::json(snap), true, std::move(vars));
    }

    prism::mcp::ProviderInvokeReplyDto InvokeAppAction(const nlohmann::json &args) const
    {
        const auto instance_id = prism::mcp::GetJsonU64(args, "instance_id");
        const std::string app_id = prism::mcp::GetJsonString(args, "app_id").value_or("");
        const auto action = prism::mcp::GetJsonString(args, "action");
        if ((!instance_id && app_id.empty()) || !action || action->empty()) {
            return prism::mcp::MakeProviderError(
                std::string(kErrInvalidArgument),
                "Provide 'action' plus either 'instance_id' or 'app_id'");
        }

        std::vector<prism::lumen::HostActionArgDto> wire_args;
        std::string parse_err;
        if (!ParseWireActionArgs(args, wire_args, parse_err)) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 std::move(parse_err));
        }

        prism::lumen::HostInspectReplyDto before;
        std::string diag;
        const auto sock = ResolveSocket(instance_id, app_id, &before, &diag);
        if (!sock) {
            return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                 std::move(diag));
        }

        if (!before.ok) {
            prism::lumen::HostInspectRequestDto probe;
            probe.op =
                std::string(prism::lumen::HostInspectOpName(prism::lumen::HostInspectOp::Inspect));
            if (!SendHostInspectRequest(*sock, probe, before, kInspectCallTimeoutMs, &diag)) {
                return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                     std::move(diag));
            }
        }

        prism::lumen::HostInspectRequestDto invoke_req;
        invoke_req.op =
            std::string(prism::lumen::HostInspectOpName(prism::lumen::HostInspectOp::InvokeAction));
        invoke_req.action_name = *action;
        invoke_req.args = std::move(wire_args);

        prism::lumen::HostInspectReplyDto reply;
        if (!SendHostInspectRequest(*sock, invoke_req, reply, kInspectCallTimeoutMs, &diag)) {
            return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                 std::move(diag), {{"action", *action}});
        }
        if (!reply.ok) {
            return prism::mcp::MakeProviderError(std::string(kErrActionFailed), reply.error,
                                                 {{"action", *action}});
        }

        const std::string pulse_target = reply.instance_id
                                             ? ("instance:" + std::to_string(reply.instance_id))
                                             : ("app:" + reply.app_id);
        prism::mcp::PulseAiHighlight(pulse_target, "Action_" + *action);

        const bool changed = reply.state_revision != before.state_revision;
        const InvokeAppActionResultDto dto{
            reply.app_id,         reply.instance_id, *action,          before.state_revision,
            reply.state_revision, changed,           std::move(reply),
        };
        prism::mcp::TemplateVars vars = {
            {"app_id", dto.app_id},
            {"instance_id", std::to_string(dto.instance_id)},
            {"action", *action},
            {"state_revision", std::to_string(dto.after_revision)},
        };
        return prism::mcp::MakeProviderOk(nlohmann::json(dto), true, std::move(vars));
    }

    prism::mcp::ProviderInvokeReplyDto HotReloadAppUi(const nlohmann::json &args) const
    {
        const auto instance_id = prism::mcp::GetJsonU64(args, "instance_id");
        const std::string app_id = prism::mcp::GetJsonString(args, "app_id").value_or("");
        if (!instance_id && app_id.empty()) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Provide either 'instance_id' or 'app_id'");
        }

        const std::string source = prism::mcp::GetJsonString(args, "source").value_or("");
        const std::string file_path = prism::mcp::GetJsonString(args, "file_path").value_or("");
        if (source.empty() == file_path.empty()) {
            return prism::mcp::MakeProviderError(
                std::string(kErrInvalidArgument),
                "Provide exactly one non-empty 'source' or 'file_path'");
        }

        prism::lumen::HostInspectReplyDto before;
        std::string diag;
        const auto sock = ResolveSocket(instance_id, app_id, &before, &diag);
        if (!sock) {
            return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                 std::move(diag));
        }

        if (!before.ok) {
            prism::lumen::HostInspectRequestDto probe;
            probe.op =
                std::string(prism::lumen::HostInspectOpName(prism::lumen::HostInspectOp::Inspect));
            if (!SendHostInspectRequest(*sock, probe, before, kInspectCallTimeoutMs, &diag)) {
                return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                     std::move(diag));
            }
        }

        prism::lumen::HostInspectRequestDto req;
        req.op =
            std::string(prism::lumen::HostInspectOpName(prism::lumen::HostInspectOp::HotReload));
        req.source = source;
        req.uri = prism::mcp::GetJsonString(args, "uri").value_or(std::string(kDefaultLumenUri));
        req.file_path = file_path;

        prism::lumen::HostInspectReplyDto reply;
        if (!SendHostInspectRequest(*sock, req, reply, kHotReloadCallTimeoutMs, &diag)) {
            return prism::mcp::MakeProviderError(std::string(kErrAppInspectUnavailable),
                                                 std::move(diag));
        }
        if (!reply.ok) {
            return prism::mcp::MakeProviderError(std::string(kErrHotReloadFailed), reply.error);
        }

        const std::string pulse_target = reply.instance_id
                                             ? ("instance:" + std::to_string(reply.instance_id))
                                             : ("app:" + reply.app_id);
        prism::mcp::PulseAiHighlight(pulse_target, "HotReload_" + reply.app_id);

        const bool gen_advanced = reply.ir_generation > before.ir_generation;
        const LumenHotReloadResultDto dto{
            reply.app_id,        reply.instance_id, before.ir_generation,
            reply.ir_generation, gen_advanced,      std::move(reply),
        };
        prism::mcp::TemplateVars vars = {
            {"app_id", dto.app_id},
            {"instance_id", std::to_string(dto.instance_id)},
            {"ir_generation", std::to_string(dto.after_ir_generation)},
            {"state_revision", std::to_string(dto.snapshot.state_revision)},
        };
        return prism::mcp::MakeProviderOk(nlohmann::json(dto), gen_advanced, std::move(vars));
    }

    std::filesystem::path inspect_dir_;
};

PrismMcpProviderHandle *CreateProvider(const char *config_json)
{
    const nlohmann::json parsed = (config_json && config_json[0] != '\0')
                                      ? nlohmann::json::parse(config_json, nullptr, false)
                                      : nlohmann::json::object();
    return reinterpret_cast<PrismMcpProviderHandle *>(
        new AppHostMcpProvider(parsed.is_object() ? parsed : nlohmann::json::object()));
}

void DestroyProvider(PrismMcpProviderHandle *handle)
{
    delete reinterpret_cast<AppHostMcpProvider *>(handle);
}

int InvokeProvider(PrismMcpProviderHandle *handle, const char *tool_name,
                   const char *arguments_json, PrismMcpStringBuffer *out_reply_json)
{
    if (!handle || !tool_name || !out_reply_json) {
        return 0;
    }
    const auto *provider = reinterpret_cast<const AppHostMcpProvider *>(handle);
    const nlohmann::json parsed = (arguments_json && arguments_json[0] != '\0')
                                      ? nlohmann::json::parse(arguments_json, nullptr, false)
                                      : nlohmann::json::object();
    const auto reply =
        provider->Invoke(tool_name, parsed.is_object() ? parsed : nlohmann::json::object());
    return prism::mcp::WriteJsonToBuffer(nlohmann::json(reply), out_reply_json) ? 1 : 0;
}

int OverviewProvider(PrismMcpProviderHandle *handle, PrismMcpStringBuffer *out_overview_json)
{
    if (!handle || !out_overview_json) {
        return 0;
    }
    const auto *provider = reinterpret_cast<const AppHostMcpProvider *>(handle);
    const auto reply = provider->Overview();
    return prism::mcp::WriteJsonToBuffer(nlohmann::json(reply), out_overview_json) ? 1 : 0;
}

const PrismMcpProviderVTable kVTable = {
    PRISM_MCP_PROVIDER_ABI_VERSION,
    kProviderId.data(),
    CreateProvider,
    DestroyProvider,
    InvokeProvider,
    OverviewProvider,
    nullptr,
    prism::mcp::FreeStringBuffer,
};

} // namespace

extern "C" __attribute__((visibility("default"))) const PrismMcpProviderVTable *
prism_mcp_provider_entry(void)
{
    return &kVTable;
}
