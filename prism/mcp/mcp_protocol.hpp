#pragma once

#include "mcp_dto.hpp"
#include "mcp_types.hpp"

#include "prism/capture/capture_contract.hpp"
#include "prism/svc/contracts.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::mcp {

using TemplateVars = std::map<std::string, std::string>;

struct McpConfig {
    std::filesystem::path svc_socket;
    std::string wm_socket;
    std::string launch_socket;
    std::filesystem::path inspect_dir;
    std::filesystem::path capture_socket;
    std::filesystem::path resources_dir;
    std::string app_id{PRISM_MCP_DEFAULT_APP_ID};
    bool allow_system_write{false};
};

struct ServiceCallOutcome {
    bool transport_ok{false};
    svc::Status status{svc::Status::Unavailable};
    nlohmann::json payload = nlohmann::json::object();
    std::string detail;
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
    std::uint32_t pid{0};
    std::string milestone;
    std::string detail;
    std::uint64_t launch_ms{0};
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

struct LumenValidateOutcome {
    bool ok{false};
    nlohmann::json report = nlohmann::json::object();
    std::vector<lumen::HostSlotSnapshotDto> slots;
    std::vector<lumen::HostActionMetaDto> actions;
    std::string error_message;
    std::uint32_t line{0};
    std::uint32_t column{0};
};

struct AppInspectOutcome {
    bool ok{false};
    bool host_reachable{false};
    lumen::HostInspectReplyDto snapshot;
    std::string error;
};

struct AppActionOutcome {
    bool ok{false};
    bool host_reachable{false};
    std::uint64_t before_revision{0};
    lumen::HostInspectReplyDto snapshot;
    std::string error;
};

struct HotReloadOutcome {
    bool ok{false};
    bool host_reachable{false};
    std::uint64_t before_ir_generation{0};
    lumen::HostInspectReplyDto snapshot;
    std::string error;
};

class McpCatalog {
public:
    explicit McpCatalog(const std::filesystem::path &explicit_dir = {});

    const std::filesystem::path &RootDir() const noexcept
    {
        return root_dir_;
    }

    bool Loaded() const noexcept
    {
        return loaded_;
    }

    std::string LoadInstructions() const;
    std::vector<McpPublicResourceDto> PublicResources() const;
    std::vector<McpPublicPromptDto> PublicPrompts() const;
    std::vector<McpPublicToolDto> PublicTools() const;

    const ResourceSpecDto *FindResourceByUri(std::string_view uri) const noexcept;
    const ResourceSpecDto *FindGuideByTopic(std::string_view topic) const noexcept;
    const ToolSpecDto *FindTool(std::string_view name) const noexcept;
    const PromptSpecDto *FindPrompt(std::string_view name) const noexcept;
    const ErrorTemplateDto *FindErrorTemplate(std::string_view code) const noexcept;

    std::optional<std::string> ReadRelativeFile(std::string_view relative_path) const;
    std::optional<McpPromptReplyDto> RenderPrompt(std::string_view name,
                                                  const nlohmann::json &arguments) const;

    static std::string RenderTemplate(std::string_view tmpl, const TemplateVars &vars);

private:
    static std::filesystem::path ResolveResourcesDir(const std::filesystem::path &explicit_dir);

    std::filesystem::path root_dir_;
    McpCatalogDto catalog_;
    bool loaded_{false};
};

class McpErrorBuilder {
public:
    McpErrorBuilder(const McpCatalog &catalog, std::string agent_app_id);

    McpToolResult Build(McpToolType tool, McpErrorCode code, std::string detail,
                        TemplateVars extra_vars = {}) const;

    McpToolResult Build(std::string_view action, McpErrorCode code, std::string detail,
                        TemplateVars extra_vars = {}) const;

    McpToolResult BuildFromService(McpToolType tool, svc::Status status, std::string detail,
                                   TemplateVars extra_vars = {}) const;

private:
    const McpCatalog &catalog_;
    std::string agent_app_id_;
};

class McpResponseFormatter {
public:
    explicit McpResponseFormatter(const McpCatalog &catalog);

    McpToolResult Ok(McpToolType tool, nlohmann::json payload, bool verified,
                     const TemplateVars &vars = {}) const;

private:
    const McpCatalog &catalog_;
};

class PrismBridge {
public:
    explicit PrismBridge(McpConfig config);
    ~PrismBridge();

    PrismBridge(const PrismBridge &) = delete;
    PrismBridge &operator=(const PrismBridge &) = delete;

    const McpConfig &Config() const noexcept
    {
        return config_;
    }

    bool EnsureDaemonConnected(std::string *diagnostic = nullptr);
    bool DaemonConnected() const noexcept;

    ServiceCallOutcome CallService(svc::ServiceId service, std::uint32_t method_id,
                                   const nlohmann::json &request, int timeout_ms = 5000);

    WmQueryOutcome QueryWm(WmCommand command, std::string_view argument = {});
    LaunchOutcome LaunchApp(std::string_view app_id, bool new_instance = false,
                            int timeout_ms = 12000);
    ThemeOutcome QueryOrSetTheme(std::string_view theme_id, std::string_view color_scheme);
    LumenValidateOutcome ValidateLumenSource(std::string_view source, std::string_view uri);
    LumenValidateOutcome ValidateLumenFile(const std::filesystem::path &path);
    AppInspectOutcome InspectAppUi(std::optional<std::uint64_t> instance_id,
                                   std::string_view app_id);
    AppActionOutcome InvokeAppAction(std::optional<std::uint64_t> instance_id,
                                     std::string_view app_id, std::string_view action_name,
                                     const std::vector<lumen::HostActionArgDto> &args);
    HotReloadOutcome HotReloadAppUi(std::optional<std::uint64_t> instance_id,
                                    std::string_view app_id, std::string_view source,
                                    std::string_view uri, std::string_view file_path);
    std::vector<RunningAppSummaryDto> ListInspectableApps();
    capture::CaptureReplyDto RequestCapture(const capture::CaptureRequestDto &request);

private:
    std::optional<std::filesystem::path>
    ResolveAppInspectSocket(std::optional<std::uint64_t> instance_id, std::string_view app_id,
                            lumen::HostInspectReplyDto *cached_snapshot, std::string *diagnostic);
    bool SendHostInspectRequest(const std::filesystem::path &socket_path,
                                const lumen::HostInspectRequestDto &req,
                                lumen::HostInspectReplyDto &reply, int total_timeout_ms,
                                std::string *diagnostic);
    WmQueryOutcome QueryWmRaw(std::string_view command_line);
    std::string ResolveWmSocketPath() const;
    bool RegisterAgentContext(std::string *diagnostic);

    McpConfig config_;
    svc::ServiceClientConnection svc_conn_;
    bool context_registered_{false};
};

class McpToolExecutor {
public:
    McpToolExecutor(PrismBridge &bridge, const McpCatalog &catalog);

    McpToolResult Execute(McpToolType tool, const nlohmann::json &arguments);
    McpToolResult Execute(std::string_view tool_name, const nlohmann::json &arguments);

private:
    PrismBridge &bridge_;
    const McpCatalog &catalog_;
    McpErrorBuilder errors_;
    McpResponseFormatter formatter_;
};

class McpServer {
public:
    explicit McpServer(McpConfig config);

    int RunStdio();
    std::optional<nlohmann::json> HandleMessage(const nlohmann::json &request);

private:
    nlohmann::json HandleInitialize(const nlohmann::json &params);
    nlohmann::json HandlePing(const nlohmann::json &params);
    nlohmann::json HandleToolsList(const nlohmann::json &params);
    nlohmann::json HandleToolsCall(const nlohmann::json &params);
    nlohmann::json HandleResourcesList(const nlohmann::json &params);
    nlohmann::json HandleResourcesRead(const nlohmann::json &params);
    nlohmann::json HandlePromptsList(const nlohmann::json &params);
    nlohmann::json HandlePromptsGet(const nlohmann::json &params);

    McpCatalog catalog_;
    PrismBridge bridge_;
    McpToolExecutor executor_;
};

} // namespace prism::mcp
