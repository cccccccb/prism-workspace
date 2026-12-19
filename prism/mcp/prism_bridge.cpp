#include "mcp_protocol.hpp"

#include "prism/contracts/app_service.h"
#include "prism/lumen/compiler.hpp"
#include "prism/lumen/host_inspect.hpp"
#include "prism/sdk/launch_client.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace prism::mcp {

namespace {

class ServiceReplyCollector {
public:
    ServiceReplyCollector(std::uint64_t target_id, bool &done, svc::Frame &out) noexcept
        : target_id_(target_id), done_(done), out_(out)
    {
    }

    void operator()(const svc::Frame &frame) const
    {
        if (frame.header.req_id == target_id_) {
            out_ = frame;
            done_ = true;
        }
    }

private:
    std::uint64_t target_id_;
    bool &done_;
    svc::Frame &out_;
};

class ServiceEventNoop {
public:
    void operator()(const svc::Frame &) const noexcept
    {
    }
};

struct MilestoneNameEntry {
    contracts::LaunchMilestone value;
    std::string_view name;
};

constexpr std::array<MilestoneNameEntry, 9> kMilestoneNames = {{
    {contracts::LaunchMilestone::Accepted, "Accepted"},
    {contracts::LaunchMilestone::WorkerAssigned, "WorkerAssigned"},
    {contracts::LaunchMilestone::RuntimeReady, "RuntimeReady"},
    {contracts::LaunchMilestone::SurfaceConfigured, "SurfaceConfigured"},
    {contracts::LaunchMilestone::FirstPresented, "FirstPresented"},
    {contracts::LaunchMilestone::BackendReady, "BackendReady"},
    {contracts::LaunchMilestone::Failed, "Failed"},
    {contracts::LaunchMilestone::Exited, "Exited"},
    {contracts::LaunchMilestone::Activated, "Activated"},
}};

static std::string_view MilestoneName(contracts::LaunchMilestone value) noexcept
{
    for (const auto &entry : kMilestoneNames) {
        if (entry.value == value) {
            return entry.name;
        }
    }

    return "Unknown";
}

static std::string_view ThemeStatusName(contracts::ThemeStatus status) noexcept
{
    switch (status) {
    case contracts::ThemeStatus::Current:
        return "current";
    case contracts::ThemeStatus::Applied:
        return "applied";
    case contracts::ThemeStatus::Rejected:
        return "rejected";
    }

    return "unknown";
}

static void SetSocketTimeout(int fd, int seconds) noexcept
{
    struct timeval tv{};
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static LumenValidateOutcome MakeCompileSuccess(const lumen::CompileResult &compiled)
{
    LumenValidateOutcome out;
    out.ok = true;
    out.report = nlohmann::json::parse(lumen::FormatIRReportJson(compiled.ir, compiled.summary));
    out.slots = lumen::ExtractIrSlotSpecs(compiled.ir);
    out.actions = lumen::ExtractIrActions(compiled.ir);
    return out;
}

} // namespace

PrismBridge::PrismBridge(McpConfig config) : config_(std::move(config))
{
}

PrismBridge::~PrismBridge()
{
    svc_conn_.Disconnect();
}

bool PrismBridge::DaemonConnected() const noexcept
{
    return svc_conn_.Connected() && context_registered_;
}

bool PrismBridge::EnsureDaemonConnected(std::string *diagnostic)
{
    if (svc_conn_.Connected() && context_registered_) {
        return true;
    }

    svc_conn_.Disconnect();
    context_registered_ = false;

    const auto path =
        config_.svc_socket.empty() ? svc::ResolveDefaultSocketPath() : config_.svc_socket;
    if (!svc_conn_.Connect(path)) {
        if (diagnostic) {
            *diagnostic = "Failed to connect to prismd socket '" + path.string() + "'";
        }
        return false;
    }

    if (!RegisterAgentContext(diagnostic)) {
        svc_conn_.Disconnect();
        return false;
    }

    context_registered_ = true;
    return true;
}

bool PrismBridge::RegisterAgentContext(std::string *diagnostic)
{
    svc::BrokerRegisterContextRequestDto req;
    req.app_id = config_.app_id;
    req.privileged = false;
    req.capabilities = {
        PRISM_SVC_CAP_BROKER_INSPECT, PRISM_SVC_CAP_SETTINGS_READ, PRISM_SVC_CAP_SETTINGS_WRITE,
        PRISM_SVC_CAP_FS_READ,        PRISM_SVC_CAP_FS_WRITE,      PRISM_SVC_CAP_SYSTEM_INFO,
        PRISM_SVC_CAP_APPS_READ,      PRISM_SVC_CAP_APPS_LAUNCH,
    };

    if (config_.allow_system_write) {
        req.capabilities.push_back(PRISM_SVC_CAP_SYSTEM_SETTINGS_WRITE);
    }

    context_registered_ = true;
    const auto outcome =
        CallService(svc::ServiceId::Broker,
                    static_cast<std::uint32_t>(svc::BrokerMethod::RegisterClientContext),
                    nlohmann::json(req), 3000);
    if (!outcome.transport_ok || outcome.status != svc::Status::Ok) {
        context_registered_ = false;
        if (diagnostic) {
            *diagnostic = "Broker rejected MCP context registration: " + outcome.detail;
        }
        return false;
    }

    return true;
}

ServiceCallOutcome PrismBridge::CallService(svc::ServiceId service, std::uint32_t method_id,
                                            const nlohmann::json &request, int timeout_ms)
{
    ServiceCallOutcome outcome;
    std::string connect_err;
    if (!EnsureDaemonConnected(&connect_err)) {
        outcome.status = svc::Status::Unavailable;
        outcome.detail = connect_err;
        return outcome;
    }

    const std::string body = request.is_null() ? std::string("{}") : request.dump();
    const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t *>(body.data()),
                                              body.size());

    bool done = false;
    svc::Frame reply;
    const std::uint64_t req_id = svc_conn_.SendCall(
        service, method_id, bytes, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    if (req_id == 0) {
        svc_conn_.Disconnect();
        context_registered_ = false;
        outcome.status = svc::Status::Unavailable;
        outcome.detail = "Failed to send UDS frame to prismd";
        return outcome;
    }

    svc_conn_.SetHandlers(ServiceReplyCollector(req_id, done, reply), ServiceEventNoop{});

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (!done && svc_conn_.Connected() && std::chrono::steady_clock::now() < deadline) {
        svc_conn_.Pump(20);
    }

    svc_conn_.SetHandlers(ServiceEventNoop{}, ServiceEventNoop{});

    if (!done) {
        if (!svc_conn_.Connected()) {
            context_registered_ = false;
        }
        outcome.status = svc::Status::Timeout;
        outcome.detail = "Timed out waiting for prismd reply";
        return outcome;
    }

    outcome.transport_ok = true;
    outcome.status = static_cast<svc::Status>(reply.header.status_code);
    if (reply.attached_fd >= 0) {
        ::close(reply.attached_fd);
    }

    if (!reply.payload.empty()) {
        const std::string text(reinterpret_cast<const char *>(reply.payload.data()),
                               reply.payload.size());
        const auto parsed = nlohmann::json::parse(text, nullptr, false);
        if (!parsed.is_discarded()) {
            outcome.payload = parsed;
            if (parsed.is_object() && parsed.contains(PRISM_MCP_KEY_DETAIL) &&
                parsed[PRISM_MCP_KEY_DETAIL].is_string()) {
                outcome.detail = parsed[PRISM_MCP_KEY_DETAIL].get<std::string>();
            }
        } else {
            outcome.detail = text;
        }
    }

    if (outcome.detail.empty()) {
        outcome.detail = std::string(svc::StatusName(outcome.status));
    }

    return outcome;
}

std::string PrismBridge::ResolveWmSocketPath() const
{
    if (!config_.wm_socket.empty()) {
        return config_.wm_socket;
    }

    if (const char *env_sock = std::getenv(PRISM_MCP_ENV_WM_SOCKET);
        env_sock && env_sock[0] != '\0' && ::access(env_sock, F_OK) == 0) {
        return env_sock;
    }

    if (const char *runtime_dir = std::getenv(PRISM_MCP_ENV_XDG_RUNTIME_DIR);
        runtime_dir && runtime_dir[0] != '\0') {
        const std::string candidate =
            std::string(runtime_dir) + "/" + PRISM_MCP_DEFAULT_WM_SOCKET_NAME;
        if (::access(candidate.c_str(), F_OK) == 0) {
            return candidate;
        }
        return candidate;
    }

    return "/tmp/prism-ipc-" + std::to_string(::getuid()) + ".sock";
}

WmQueryOutcome PrismBridge::QueryWm(WmCommand command, std::string_view argument)
{
    const std::string_view prefix = WmCommandName(command);
    if (prefix.empty()) {
        WmQueryOutcome outcome;
        outcome.error = "Invalid WM IPC command";
        return outcome;
    }

    const std::string command_line = argument.empty()
                                         ? std::string(prefix)
                                         : (std::string(prefix) + " " + std::string(argument));
    return QueryWmRaw(command_line);
}

WmQueryOutcome PrismBridge::QueryWmRaw(std::string_view command_line)
{
    WmQueryOutcome outcome;
    const std::string sock_path = ResolveWmSocketPath();

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        outcome.error = "Failed to create AF_UNIX socket: " + std::string(std::strerror(errno));
        return outcome;
    }

    svc::ScopedFd guard(fd);
    SetSocketTimeout(fd, 3);

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (sock_path.size() >= sizeof(addr.sun_path)) {
        outcome.error = "WM socket path exceeds UNIX_PATH_MAX";
        return outcome;
    }
    std::memcpy(addr.sun_path, sock_path.c_str(), sock_path.size() + 1U);

    if (::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0) {
        outcome.error =
            "Cannot connect to prism-wm IPC '" + sock_path + "': " + std::strerror(errno);
        return outcome;
    }

    const std::string line = std::string(command_line) + "\n";
    if (::write(fd, line.data(), line.size()) != static_cast<ssize_t>(line.size())) {
        outcome.error = "Failed to write command to prism-wm IPC";
        return outcome;
    }

    std::string response;
    char buf[4096];
    while (true) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        response.append(buf, static_cast<std::size_t>(n));
    }

    const auto parsed = nlohmann::json::parse(response, nullptr, false);
    if (parsed.is_discarded()) {
        outcome.error = "Invalid JSON response from prism-wm IPC";
        return outcome;
    }

    outcome.data = parsed;
    const bool is_wm_error =
        parsed.is_object() &&
        parsed.value(PRISM_MCP_KEY_STATUS, std::string{}) == PRISM_MCP_WM_STATUS_ERROR;
    outcome.ok = !is_wm_error;
    if (!outcome.ok) {
        outcome.error = parsed.value(PRISM_MCP_KEY_MESSAGE, "WM returned error status");
    }

    return outcome;
}

LaunchOutcome PrismBridge::LaunchApp(std::string_view app_id, bool new_instance, int timeout_ms)
{
    LaunchOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    try {
        sdk::LaunchClient client(config_.launch_socket);
        const auto mode = new_instance ? contracts::LaunchMode::NewInstance
                                       : contracts::LaunchMode::ActivateOrCreate;
        const auto req_id = client.Launch(std::string(app_id), mode);
        if (req_id == 0) {
            outcome.detail = "prism-launcher unavailable or rejected launch request";
            return outcome;
        }

        bool ready = false;
        bool presented = false;
        bool activated = false;
        const auto deadline = started + std::chrono::milliseconds(timeout_ms);

        while (client.Connected() && std::chrono::steady_clock::now() < deadline) {
            for (const auto &ev : client.Pump(50)) {
                if (ev.instance.value != 0) {
                    outcome.instance_id = ev.instance.value;
                }

                if (ev.pid != 0) {
                    outcome.pid = ev.pid;
                }

                outcome.milestone = std::string(MilestoneName(ev.milestone));
                if (!ev.detail.empty()) {
                    outcome.detail = ev.detail;
                }

                if (ev.milestone == contracts::LaunchMilestone::Failed) {
                    outcome.ok = false;
                    outcome.launch_ms = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - started)
                            .count());
                    return outcome;
                }

                if (ev.milestone == contracts::LaunchMilestone::BackendReady) {
                    ready = true;
                }

                if (ev.milestone == contracts::LaunchMilestone::FirstPresented) {
                    presented = true;
                }

                if (ev.milestone == contracts::LaunchMilestone::Activated) {
                    activated = true;
                }
            }

            if (activated || (ready && presented)) {
                outcome.ok = true;
                outcome.verified = true;
                outcome.launch_ms = static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - started)
                        .count());
                return outcome;
            }
        }

        client.Cancel({req_id});
        outcome.detail = "Timed out waiting for FirstPresented/Activated milestone";
        return outcome;
    } catch (const std::exception &error) {
        outcome.detail = error.what();
        return outcome;
    }
}

ThemeOutcome PrismBridge::QueryOrSetTheme(std::string_view theme_id, std::string_view color_scheme)
{
    ThemeOutcome outcome;
    try {
        sdk::LaunchClient client(config_.launch_socket);
        const auto req = client.SelectTheme(std::string(theme_id), std::string(color_scheme));
        if (req == 0) {
            outcome.detail = "Cannot connect to prism-launcher theme controller";
            return outcome;
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (client.Connected() && std::chrono::steady_clock::now() < deadline) {
            client.Pump(50);
            for (const auto &ev : client.TakeThemeEvents()) {
                if (ev.request == req) {
                    outcome.status = std::string(ThemeStatusName(ev.status));
                    outcome.generation = ev.generation;
                    outcome.id = ev.id;
                    outcome.name = ev.name;
                    outcome.color_scheme = ev.color_scheme;
                    outcome.detail = ev.detail;
                    outcome.ok = (ev.status != contracts::ThemeStatus::Rejected);
                    return outcome;
                }
            }
        }

        outcome.detail = "Timed out waiting for theme acknowledgement";
        return outcome;
    } catch (const std::exception &error) {
        outcome.detail = error.what();
        return outcome;
    }
}

LumenValidateOutcome PrismBridge::ValidateLumenSource(std::string_view source, std::string_view uri)
{
    try {
        const auto compiled = lumen::CompileMemory(source, uri);
        return MakeCompileSuccess(compiled);
    } catch (const compiler::CompilerError &error) {
        LumenValidateOutcome out;
        out.error_message = error.what();
        out.line = static_cast<std::uint32_t>(error.Span().begin.line);
        out.column = static_cast<std::uint32_t>(error.Span().begin.column);
        return out;
    } catch (const std::exception &error) {
        LumenValidateOutcome out;
        out.error_message = error.what();
        return out;
    }
}

LumenValidateOutcome PrismBridge::ValidateLumenFile(const std::filesystem::path &path)
{
    try {
        const auto compiled = lumen::CompileFile(path);
        return MakeCompileSuccess(compiled);
    } catch (const compiler::CompilerError &error) {
        LumenValidateOutcome out;
        out.error_message = error.what();
        out.line = static_cast<std::uint32_t>(error.Span().begin.line);
        out.column = static_cast<std::uint32_t>(error.Span().begin.column);
        return out;
    } catch (const std::exception &error) {
        LumenValidateOutcome out;
        out.error_message = error.what();
        return out;
    }
}

} // namespace prism::mcp
