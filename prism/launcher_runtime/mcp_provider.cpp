#include "mcp_provider_theme_p.hpp"
#include "prism/contracts/app_service.h"
#include "prism/mcp/ai_presence.hpp"
#include "prism/mcp/provider_abi.h"
#include "prism/mcp/provider_dto.hpp"
#include "prism/sdk/launch_client.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace {

constexpr std::string_view kProviderId = "wm";
constexpr const char *kEnvWmSocket = "PRISMSOCK";
constexpr const char *kEnvRuntimeDir = "XDG_RUNTIME_DIR";
constexpr std::string_view kDefaultWmSocketName = "prism-ipc.sock";
constexpr std::string_view kWmStatusError = "error";

constexpr std::string_view kToolGetWindowTree = "prism_get_window_tree";
constexpr std::string_view kToolLaunchApp = "prism_launch_app";
constexpr std::string_view kToolWindowControl = "prism_window_control";

constexpr std::string_view kErrInvalidArgument = "invalid_argument";
constexpr std::string_view kErrWmUnavailable = "wm_unavailable";
constexpr std::string_view kErrWmCommandFailed = "wm_command_failed";
constexpr std::string_view kErrLaunchFailed = "launch_failed";
constexpr std::string_view kErrThemeRejected = "theme_rejected";
constexpr std::string_view kErrInternalError = "internal_error";
constexpr std::string_view kErrUnknownTool = "unknown_tool";

enum class WmCommand {
    None,
    GetOutputs,
    GetTree,
    GetStatus,
    Focus,
    Swap,
    Workspace,
    MoveWorkspace,
    Layout,
    Fold,
    Fullscreen,
    Close,
    Preset,
    Equalize,
    FlipAxis,
    Highlight,
};

enum class WindowControlOp {
    Focus,
    Swap,
    Workspace,
    MoveWorkspace,
    Layout,
    Preset,
    Equalize,
    FlipAxis,
    Highlight,
    Fold,
    Fullscreen,
    Close,
    GetTheme,
    SetTheme,
    SetColorScheme,
    ListThemes,
};

enum class WindowControlCategory {
    WmDirect,
    Theme,
};

struct WmCommandEntry {
    WmCommand cmd;
    std::string_view name;
};

constexpr std::array<WmCommandEntry, 15> kWmCommands = {{
    {WmCommand::GetOutputs, "get_outputs"},
    {WmCommand::GetTree, "get_tree"},
    {WmCommand::GetStatus, "get_status"},
    {WmCommand::Focus, "focus"},
    {WmCommand::Swap, "swap"},
    {WmCommand::Workspace, "workspace"},
    {WmCommand::MoveWorkspace, "move_workspace"},
    {WmCommand::Layout, "layout"},
    {WmCommand::Fold, "fold"},
    {WmCommand::Fullscreen, "fullscreen"},
    {WmCommand::Close, "close"},
    {WmCommand::Preset, "preset"},
    {WmCommand::Equalize, "equalize"},
    {WmCommand::FlipAxis, "flip_axis"},
    {WmCommand::Highlight, "highlight"},
}};

struct WindowControlOpSpec {
    WindowControlOp op;
    std::string_view name;
    WindowControlCategory category;
    WmCommand wm_command;
    bool requires_value;
    bool supports_target;
};

constexpr std::array<WindowControlOpSpec, 16> kControlOps = {{
    {WindowControlOp::Focus, "focus", WindowControlCategory::WmDirect, WmCommand::Focus, true,
     true},
    {WindowControlOp::Swap, "swap", WindowControlCategory::WmDirect, WmCommand::Swap, true, false},
    {WindowControlOp::Workspace, "workspace", WindowControlCategory::WmDirect, WmCommand::Workspace,
     true, false},
    {WindowControlOp::MoveWorkspace, "move_workspace", WindowControlCategory::WmDirect,
     WmCommand::MoveWorkspace, true, true},
    {WindowControlOp::Layout, "layout", WindowControlCategory::WmDirect, WmCommand::Layout, true,
     false},
    {WindowControlOp::Preset, "preset", WindowControlCategory::WmDirect, WmCommand::Preset, true,
     false},
    {WindowControlOp::Equalize, "equalize", WindowControlCategory::WmDirect, WmCommand::Equalize,
     false, false},
    {WindowControlOp::FlipAxis, "flip_axis", WindowControlCategory::WmDirect, WmCommand::FlipAxis,
     false, false},
    {WindowControlOp::Highlight, "highlight", WindowControlCategory::WmDirect, WmCommand::Highlight,
     false, true},
    {WindowControlOp::Fold, "fold", WindowControlCategory::WmDirect, WmCommand::Fold, false, false},
    {WindowControlOp::Fullscreen, "fullscreen", WindowControlCategory::WmDirect,
     WmCommand::Fullscreen, false, true},
    {WindowControlOp::Close, "close", WindowControlCategory::WmDirect, WmCommand::Close, false,
     true},
    {WindowControlOp::GetTheme, "get_theme", WindowControlCategory::Theme, WmCommand::None, false,
     false},
    {WindowControlOp::SetTheme, "set_theme", WindowControlCategory::Theme, WmCommand::None, true,
     false},
    {WindowControlOp::SetColorScheme, "set_color_scheme", WindowControlCategory::Theme,
     WmCommand::None, true, false},
    {WindowControlOp::ListThemes, "list_themes", WindowControlCategory::Theme, WmCommand::None,
     false, false},
}};

bool ContainsWhitespace(std::string_view text) noexcept
{
    for (const char ch : text) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            return true;
        }
    }
    return false;
}

std::string_view WmCommandName(WmCommand cmd) noexcept
{
    for (const auto &entry : kWmCommands) {
        if (entry.cmd == cmd) {
            return entry.name;
        }
    }
    return {};
}

const WindowControlOpSpec *FindWindowControlOp(std::string_view name) noexcept
{
    for (const auto &entry : kControlOps) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

std::string_view MilestoneName(prism::contracts::LaunchMilestone value) noexcept
{
    using M = prism::contracts::LaunchMilestone;
    switch (value) {
    case M::Accepted:
        return "Accepted";
    case M::WorkerAssigned:
        return "WorkerAssigned";
    case M::RuntimeReady:
        return "RuntimeReady";
    case M::SurfaceConfigured:
        return "SurfaceConfigured";
    case M::FirstPresented:
        return "FirstPresented";
    case M::BackendReady:
        return "BackendReady";
    case M::Failed:
        return "Failed";
    case M::Exited:
        return "Exited";
    case M::Activated:
        return "Activated";
    }
    return "Unknown";
}

std::string_view ThemeStatusName(prism::contracts::ThemeStatus status) noexcept
{
    switch (status) {
    case prism::contracts::ThemeStatus::Current:
        return "current";
    case prism::contracts::ThemeStatus::Applied:
        return "applied";
    case prism::contracts::ThemeStatus::Rejected:
        return "rejected";
    }
    return "unknown";
}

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

struct WmQueryOutcome {
    bool ok{false};
    nlohmann::json data = nlohmann::json::object();
    std::string error;
};

struct LaunchOutcome {
    bool ok{false};
    bool verified{false};
    std::uint64_t instance_id{0};
    std::int64_t pid{0};
    std::string milestone;
    std::uint64_t launch_ms{0};
    std::string detail;
};

struct ThemeOutcome {
    bool ok{false};
    std::string status;
    std::uint64_t generation{0};
    std::string id;
    std::string name;
    std::string color_scheme;
    std::string detail;
};

struct WmOverviewDto {
    bool connected{false};
    nlohmann::json outputs = nlohmann::json::object();
    nlohmann::json tree = nlohmann::json::object();
    nlohmann::json status = nlohmann::json::object();
    std::string error;
};

struct ThemeOverviewDto {
    bool connected{false};
    std::string id;
    std::string name;
    std::string color_scheme;
    std::uint64_t generation{0};
    std::vector<prism::launcher::mcp_detail::ThemeDescriptorDto> available_themes;
};

struct WindowTreeResultDto {
    nlohmann::json outputs = nlohmann::json::object();
    nlohmann::json tree = nlohmann::json::object();
};

struct LaunchAppResultDto {
    std::string app_id;
    std::uint64_t instance_id{0};
    std::int64_t pid{0};
    std::string milestone;
    std::uint64_t launch_ms{0};
    std::string detail;
    nlohmann::json window_tree = nlohmann::json::object();
};

struct ThemeControlResultDto {
    std::string status;
    std::uint64_t generation{0};
    std::string id;
    std::string name;
    std::string color_scheme;
};

struct WmCommandResultDto {
    std::string command;
    nlohmann::json wm_reply = nlohmann::json::object();
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(WmOverviewDto, connected, outputs, tree, status, error)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeOverviewDto, connected, id, name, color_scheme, generation,
                                   available_themes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(WindowTreeResultDto, outputs, tree)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LaunchAppResultDto, app_id, instance_id, pid, milestone,
                                   launch_ms, detail, window_tree)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeControlResultDto, status, generation, id, name,
                                   color_scheme)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(WmCommandResultDto, command, wm_reply)

class WmMcpProvider {
public:
    explicit WmMcpProvider(const nlohmann::json &config)
    {
        wm_socket_ = prism::mcp::GetJsonString(config, prism::mcp::kConfigKeyWmSocket).value_or("");
        launch_socket_ =
            prism::mcp::GetJsonString(config, prism::mcp::kConfigKeyLaunchSocket).value_or("");
        themes_root_ = prism::mcp::GetJsonString(config, "themes_root").value_or("");
    }

    prism::mcp::ProviderInvokeReplyDto Invoke(std::string_view tool_name,
                                              const nlohmann::json &args) const
    {
        if (tool_name == kToolGetWindowTree) {
            return GetWindowTree();
        }
        if (tool_name == kToolLaunchApp) {
            return LaunchAppTool(args);
        }
        if (tool_name == kToolWindowControl) {
            return WindowControlTool(args);
        }

        return prism::mcp::MakeProviderError(std::string(kErrUnknownTool), std::string(tool_name));
    }

    prism::mcp::ProviderOverviewReplyDto Overview() const
    {
        const auto outputs = QueryWm(WmCommand::GetOutputs);
        const auto tree = QueryWm(WmCommand::GetTree);
        const auto status = QueryWm(WmCommand::GetStatus);
        const auto theme = QueryOrSetTheme({}, {});

        const WmOverviewDto wm_dto{
            outputs.ok,
            outputs.ok ? outputs.data : nlohmann::json::object(),
            tree.ok ? tree.data : nlohmann::json::object(),
            status.ok ? status.data : nlohmann::json::object(),
            outputs.ok ? std::string{} : outputs.error,
        };
        const ThemeOverviewDto theme_dto{
            theme.ok,         theme.id,
            theme.name,       theme.color_scheme,
            theme.generation, prism::launcher::mcp_detail::CollectAvailableThemes(themes_root_),
        };

        prism::mcp::ProviderOverviewReplyDto reply;
        reply.ok = outputs.ok;
        reply.fragment = {
            {"wm", nlohmann::json(wm_dto)},
            {"theme", nlohmann::json(theme_dto)},
        };
        reply.summary_vars = {{"wm_state", outputs.ok ? "connected" : "offline"}};
        return reply;
    }

private:
    std::string ResolveWmSocketPath() const
    {
        if (!wm_socket_.empty()) {
            return wm_socket_;
        }
        if (const char *env_sock = std::getenv(kEnvWmSocket);
            env_sock && env_sock[0] != '\0' && ::access(env_sock, F_OK) == 0) {
            return env_sock;
        }
        if (const char *runtime_dir = std::getenv(kEnvRuntimeDir);
            runtime_dir && runtime_dir[0] != '\0') {
            return std::string(runtime_dir) + "/" + std::string(kDefaultWmSocketName);
        }
        return "/tmp/prism-ipc-" + std::to_string(::getuid()) + ".sock";
    }

    WmQueryOutcome QueryWm(WmCommand command, std::string_view argument = {}) const
    {
        WmQueryOutcome outcome;
        const std::string_view prefix = WmCommandName(command);
        if (prefix.empty()) {
            outcome.error = "Invalid WM IPC command";
            return outcome;
        }

        const std::string cmd_line = argument.empty()
                                         ? std::string(prefix)
                                         : (std::string(prefix) + " " + std::string(argument));
        const std::string sock_path = ResolveWmSocketPath();

        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            outcome.error = "Failed to create AF_UNIX socket: " + std::string(std::strerror(errno));
            return outcome;
        }

        ScopedFd guard(fd);
        struct timeval tv{3, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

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

        const std::string wire = cmd_line + "\n";
        if (::write(fd, wire.data(), wire.size()) != static_cast<ssize_t>(wire.size())) {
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
        const bool is_err =
            parsed.is_object() && parsed.value("status", std::string{}) == kWmStatusError;
        outcome.ok = !is_err;
        if (!outcome.ok) {
            outcome.error = parsed.value("message", "WM returned error status");
        }
        return outcome;
    }

    LaunchOutcome LaunchApp(std::string_view app_id, bool new_instance,
                            int timeout_ms = 12000) const
    {
        LaunchOutcome outcome;
        const auto started = std::chrono::steady_clock::now();

        try {
            prism::sdk::LaunchClient client(launch_socket_);
            const auto mode = new_instance ? prism::contracts::LaunchMode::NewInstance
                                           : prism::contracts::LaunchMode::ActivateOrCreate;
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

                    if (ev.milestone == prism::contracts::LaunchMilestone::Failed) {
                        outcome.ok = false;
                        outcome.launch_ms = static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - started)
                                .count());
                        return outcome;
                    }
                    if (ev.milestone == prism::contracts::LaunchMilestone::BackendReady) {
                        ready = true;
                    }
                    if (ev.milestone == prism::contracts::LaunchMilestone::FirstPresented) {
                        presented = true;
                    }
                    if (ev.milestone == prism::contracts::LaunchMilestone::Activated) {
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

    ThemeOutcome QueryOrSetTheme(std::string_view theme_id, std::string_view color_scheme) const
    {
        ThemeOutcome outcome;
        try {
            prism::sdk::LaunchClient client(launch_socket_);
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
                        outcome.ok = (ev.status != prism::contracts::ThemeStatus::Rejected);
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

    prism::mcp::ProviderInvokeReplyDto GetWindowTree() const
    {
        const auto outputs = QueryWm(WmCommand::GetOutputs);
        const auto tree = QueryWm(WmCommand::GetTree);
        if (!tree.ok) {
            return prism::mcp::MakeProviderError(std::string(kErrWmUnavailable), tree.error);
        }

        const WindowTreeResultDto dto{outputs.data, tree.data};
        return prism::mcp::MakeProviderOk(nlohmann::json(dto), true);
    }

    prism::mcp::ProviderInvokeReplyDto LaunchAppTool(const nlohmann::json &args) const
    {
        const auto app_id = prism::mcp::GetJsonString(args, "app_id");
        if (!app_id || app_id->empty()) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Missing required parameter 'app_id'");
        }

        const bool new_instance = prism::mcp::GetJsonBool(args, "new_instance", false);
        const auto launched = LaunchApp(*app_id, new_instance);
        if (!launched.ok) {
            return prism::mcp::MakeProviderError(std::string(kErrLaunchFailed), launched.detail,
                                                 {{"app_id", *app_id}});
        }

        prism::mcp::PulseAiHighlight("app:" + *app_id, "Launched_" + *app_id);
        const auto tree = QueryWm(WmCommand::GetTree);
        const LaunchAppResultDto dto{
            *app_id,
            launched.instance_id,
            launched.pid,
            launched.milestone,
            launched.launch_ms,
            launched.detail,
            tree.ok ? tree.data : nlohmann::json::object(),
        };
        return prism::mcp::MakeProviderOk(nlohmann::json(dto), launched.verified,
                                          {{"app_id", *app_id},
                                           {"instance_id", std::to_string(launched.instance_id)},
                                           {"pid", std::to_string(launched.pid)},
                                           {"milestone", launched.milestone}});
    }

    prism::mcp::ProviderInvokeReplyDto WindowControlTool(const nlohmann::json &args) const
    {
        const auto op_str = prism::mcp::GetJsonString(args, "op");
        if (!op_str || op_str->empty()) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Missing required parameter 'op'");
        }

        const auto *spec = FindWindowControlOp(*op_str);
        if (!spec) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Unsupported op '" + *op_str + "'");
        }

        const std::string value = prism::mcp::GetJsonString(args, "value").value_or("");
        const auto node_id = prism::mcp::GetJsonU64(args, "node_id");
        const auto instance_id = prism::mcp::GetJsonU64(args, "instance_id");
        const std::string app_id = prism::mcp::GetJsonString(args, "app_id").value_or("");

        std::string target_selector;
        if (node_id && *node_id != 0) {
            target_selector = "node:" + std::to_string(*node_id);
        } else if (instance_id && *instance_id != 0) {
            target_selector = "instance:" + std::to_string(*instance_id);
        } else if (!app_id.empty()) {
            if (ContainsWhitespace(app_id)) {
                return prism::mcp::MakeProviderError(
                    std::string(kErrInvalidArgument),
                    "Parameter 'app_id' must not contain whitespace");
            }
            target_selector = "app:" + app_id;
        }

        if (!target_selector.empty() && !spec->supports_target) {
            return prism::mcp::MakeProviderError(
                std::string(kErrInvalidArgument),
                "Operation '" + std::string(spec->name) +
                    "' does not support target selectors (node_id/instance_id/app_id)");
        }

        const bool focus_with_target =
            (spec->op == WindowControlOp::Focus && !target_selector.empty());
        if (spec->requires_value && value.empty() && !focus_with_target) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Operation '" + std::string(spec->name) +
                                                     "' requires non-empty 'value'");
        }

        if (ContainsWhitespace(value)) {
            return prism::mcp::MakeProviderError(std::string(kErrInvalidArgument),
                                                 "Parameter 'value' must not contain whitespace");
        }

        if (spec->category == WindowControlCategory::Theme) {
            if (spec->op == WindowControlOp::ListThemes) {
                const prism::launcher::mcp_detail::ThemeListResultDto dto{
                    prism::launcher::mcp_detail::CollectAvailableThemes(themes_root_)};
                return prism::mcp::MakeProviderOk(nlohmann::json(dto), true,
                                                  {{"command", std::string(spec->name)}});
            }
            std::string_view tid;
            std::string_view scheme;
            if (spec->op == WindowControlOp::SetTheme) {
                tid = value;
            } else if (spec->op == WindowControlOp::SetColorScheme) {
                scheme = value;
            }

            const auto res = QueryOrSetTheme(tid, scheme);
            if (!res.ok) {
                return prism::mcp::MakeProviderError(std::string(kErrThemeRejected), res.detail);
            }

            const ThemeControlResultDto dto{res.status, res.generation, res.id, res.name,
                                            res.color_scheme};
            const std::string cmd =
                value.empty() ? std::string(spec->name) : (std::string(spec->name) + " " + value);
            return prism::mcp::MakeProviderOk(nlohmann::json(dto), true, {{"command", cmd}});
        }

        std::string wm_arg;
        if (spec->op == WindowControlOp::Focus && !target_selector.empty()) {
            wm_arg = target_selector;
        } else if (!value.empty() && !target_selector.empty()) {
            wm_arg = value + " " + target_selector;
        } else if (!value.empty()) {
            wm_arg = value;
        } else if (!target_selector.empty()) {
            wm_arg = target_selector;
        }

        const auto wm_res = QueryWm(spec->wm_command, wm_arg);
        if (!wm_res.ok) {
            return prism::mcp::MakeProviderError(std::string(kErrWmCommandFailed), wm_res.error);
        }

        if (spec->op != WindowControlOp::Highlight) {
            const std::string_view pulse_target = !target_selector.empty()
                                                      ? std::string_view(target_selector)
                                                      : std::string_view("focused");
            prism::mcp::PulseAiHighlight(pulse_target, "WM_" + std::string(spec->name));
        }

        const std::string_view cmd_name = WmCommandName(spec->wm_command);
        const std::string cmd =
            wm_arg.empty() ? std::string(cmd_name) : (std::string(cmd_name) + " " + wm_arg);
        const WmCommandResultDto dto{cmd, wm_res.data};
        return prism::mcp::MakeProviderOk(nlohmann::json(dto), true, {{"command", cmd}});
    }

    std::string wm_socket_;
    std::string launch_socket_;
    std::string themes_root_;
};

PrismMcpProviderHandle *CreateProvider(const char *config_json)
{
    const nlohmann::json parsed = (config_json && config_json[0] != '\0')
                                      ? nlohmann::json::parse(config_json, nullptr, false)
                                      : nlohmann::json::object();
    return reinterpret_cast<PrismMcpProviderHandle *>(
        new WmMcpProvider(parsed.is_object() ? parsed : nlohmann::json::object()));
}

void DestroyProvider(PrismMcpProviderHandle *handle)
{
    delete reinterpret_cast<WmMcpProvider *>(handle);
}

int InvokeProvider(PrismMcpProviderHandle *handle, const char *tool_name,
                   const char *arguments_json, PrismMcpStringBuffer *out_reply_json)
{
    if (!handle || !tool_name || !out_reply_json) {
        return 0;
    }
    const auto *provider = reinterpret_cast<const WmMcpProvider *>(handle);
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
    const auto *provider = reinterpret_cast<const WmMcpProvider *>(handle);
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
