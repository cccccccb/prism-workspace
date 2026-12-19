#include "mcp_types.hpp"

#include <array>

namespace prism::mcp {

namespace {

struct ErrorCodeEntry {
    McpErrorCode code;
    std::string_view name;
};

constexpr std::array<ErrorCodeEntry, 16> kErrorCodeTable = {{
    {McpErrorCode::InvalidArgument, PRISM_MCP_ERR_INVALID_ARGUMENT},
    {McpErrorCode::NotFound, PRISM_MCP_ERR_NOT_FOUND},
    {McpErrorCode::PermissionDenied, PRISM_MCP_ERR_PERMISSION_DENIED},
    {McpErrorCode::Unavailable, PRISM_MCP_ERR_UNAVAILABLE},
    {McpErrorCode::Timeout, PRISM_MCP_ERR_TIMEOUT},
    {McpErrorCode::WmUnavailable, PRISM_MCP_ERR_WM_UNAVAILABLE},
    {McpErrorCode::WmCommandFailed, PRISM_MCP_ERR_WM_COMMAND_FAILED},
    {McpErrorCode::LaunchFailed, PRISM_MCP_ERR_LAUNCH_FAILED},
    {McpErrorCode::ThemeRejected, PRISM_MCP_ERR_THEME_REJECTED},
    {McpErrorCode::CompileError, PRISM_MCP_ERR_COMPILE_ERROR},
    {McpErrorCode::AppInspectUnavailable, PRISM_MCP_ERR_APP_INSPECT_UNAVAILABLE},
    {McpErrorCode::ActionFailed, PRISM_MCP_ERR_ACTION_FAILED},
    {McpErrorCode::HotReloadFailed, PRISM_MCP_ERR_HOT_RELOAD_FAILED},
    {McpErrorCode::ScreenshotFailed, PRISM_MCP_ERR_SCREENSHOT_FAILED},
    {McpErrorCode::UnknownTool, PRISM_MCP_ERR_UNKNOWN_TOOL},
    {McpErrorCode::InternalError, PRISM_MCP_ERR_INTERNAL},
}};

struct ServiceStatusEntry {
    svc::Status status;
    McpErrorCode code;
};

constexpr std::array<ServiceStatusEntry, 7> kServiceStatusTable = {{
    {svc::Status::InvalidArgument, McpErrorCode::InvalidArgument},
    {svc::Status::PermissionDenied, McpErrorCode::PermissionDenied},
    {svc::Status::RequiresConfirmation, McpErrorCode::PermissionDenied},
    {svc::Status::NotFound, McpErrorCode::NotFound},
    {svc::Status::Timeout, McpErrorCode::Timeout},
    {svc::Status::Unavailable, McpErrorCode::Unavailable},
    {svc::Status::InternalError, McpErrorCode::InternalError},
}};

struct RpcMethodEntry {
    McpRpcMethod method;
    std::string_view name;
};

constexpr std::array<RpcMethodEntry, 9> kRpcMethodTable = {{
    {McpRpcMethod::Initialize, PRISM_MCP_METHOD_INITIALIZE},
    {McpRpcMethod::Initialized, PRISM_MCP_METHOD_INITIALIZED},
    {McpRpcMethod::Ping, PRISM_MCP_METHOD_PING},
    {McpRpcMethod::ToolsList, PRISM_MCP_METHOD_TOOLS_LIST},
    {McpRpcMethod::ToolsCall, PRISM_MCP_METHOD_TOOLS_CALL},
    {McpRpcMethod::ResourcesList, PRISM_MCP_METHOD_RESOURCES_LIST},
    {McpRpcMethod::ResourcesRead, PRISM_MCP_METHOD_RESOURCES_READ},
    {McpRpcMethod::PromptsList, PRISM_MCP_METHOD_PROMPTS_LIST},
    {McpRpcMethod::PromptsGet, PRISM_MCP_METHOD_PROMPTS_GET},
}};

struct DynamicResourceEntry {
    DynamicResourceType type;
    std::string_view uri;
};

constexpr std::array<DynamicResourceEntry, 2> kDynamicResourceTable = {{
    {DynamicResourceType::DesktopState, PRISM_MCP_URI_DESKTOP_STATE},
    {DynamicResourceType::ServicesCatalog, PRISM_MCP_URI_SERVICES_CATALOG},
}};

struct ToolTypeEntry {
    McpToolType type;
    std::string_view name;
};

constexpr std::array<ToolTypeEntry, 18> kToolTypeTable = {{
    {McpToolType::ReadGuide, PRISM_MCP_TOOL_READ_GUIDE},
    {McpToolType::GetOverview, PRISM_MCP_TOOL_GET_OVERVIEW},
    {McpToolType::ListServices, PRISM_MCP_TOOL_LIST_SERVICES},
    {McpToolType::GetWindowTree, PRISM_MCP_TOOL_GET_WINDOW_TREE},
    {McpToolType::SystemInfo, PRISM_MCP_TOOL_SYSTEM_INFO},
    {McpToolType::LaunchApp, PRISM_MCP_TOOL_LAUNCH_APP},
    {McpToolType::WindowControl, PRISM_MCP_TOOL_WINDOW_CONTROL},
    {McpToolType::SettingsGet, PRISM_MCP_TOOL_SETTINGS_GET},
    {McpToolType::SettingsSet, PRISM_MCP_TOOL_SETTINGS_SET},
    {McpToolType::FsList, PRISM_MCP_TOOL_FS_LIST},
    {McpToolType::FsRead, PRISM_MCP_TOOL_FS_READ},
    {McpToolType::FsWrite, PRISM_MCP_TOOL_FS_WRITE},
    {McpToolType::LumenValidate, PRISM_MCP_TOOL_LUMEN_VALIDATE},
    {McpToolType::CallService, PRISM_MCP_TOOL_CALL_SERVICE},
    {McpToolType::InspectAppUi, PRISM_MCP_TOOL_INSPECT_APP_UI},
    {McpToolType::InvokeAppAction, PRISM_MCP_TOOL_INVOKE_APP_ACTION},
    {McpToolType::LumenHotReload, PRISM_MCP_TOOL_LUMEN_HOT_RELOAD},
    {McpToolType::CaptureScreenshot, PRISM_MCP_TOOL_CAPTURE_SCREENSHOT},
}};

struct WmCommandEntry {
    WmCommand command;
    std::string_view name;
};

constexpr std::array<WmCommandEntry, 11> kWmCommandTable = {{
    {WmCommand::GetOutputs, PRISM_MCP_WM_CMD_GET_OUTPUTS},
    {WmCommand::GetTree, PRISM_MCP_WM_CMD_GET_TREE},
    {WmCommand::GetStatus, PRISM_MCP_WM_CMD_GET_STATUS},
    {WmCommand::Focus, PRISM_MCP_WM_CMD_FOCUS},
    {WmCommand::Swap, PRISM_MCP_WM_CMD_SWAP},
    {WmCommand::Workspace, PRISM_MCP_WM_CMD_WORKSPACE},
    {WmCommand::MoveWorkspace, PRISM_MCP_WM_CMD_MOVE_WORKSPACE},
    {WmCommand::Layout, PRISM_MCP_WM_CMD_LAYOUT},
    {WmCommand::Fold, PRISM_MCP_WM_CMD_FOLD},
    {WmCommand::Fullscreen, PRISM_MCP_WM_CMD_FULLSCREEN},
    {WmCommand::Close, PRISM_MCP_WM_CMD_CLOSE},
}};

constexpr std::array<WindowControlOpSpec, 11> kWindowControlOpTable = {{
    {WindowControlOp::Focus, PRISM_MCP_OP_FOCUS, WindowControlCategory::WmDirect, true,
     WmCommand::Focus},
    {WindowControlOp::Swap, PRISM_MCP_OP_SWAP, WindowControlCategory::WmDirect, true,
     WmCommand::Swap},
    {WindowControlOp::Workspace, PRISM_MCP_OP_WORKSPACE, WindowControlCategory::WmDirect, true,
     WmCommand::Workspace},
    {WindowControlOp::MoveWorkspace, PRISM_MCP_OP_MOVE_WORKSPACE, WindowControlCategory::WmDirect,
     true, WmCommand::MoveWorkspace},
    {WindowControlOp::Layout, PRISM_MCP_OP_LAYOUT, WindowControlCategory::WmDirect, true,
     WmCommand::Layout},
    {WindowControlOp::Fold, PRISM_MCP_OP_FOLD, WindowControlCategory::WmDirect, false,
     WmCommand::Fold},
    {WindowControlOp::Fullscreen, PRISM_MCP_OP_FULLSCREEN, WindowControlCategory::WmDirect, false,
     WmCommand::Fullscreen},
    {WindowControlOp::Close, PRISM_MCP_OP_CLOSE, WindowControlCategory::WmDirect, false,
     WmCommand::Close},
    {WindowControlOp::GetTheme, PRISM_MCP_OP_GET_THEME, WindowControlCategory::Theme, false,
     WmCommand::None},
    {WindowControlOp::SetTheme, PRISM_MCP_OP_SET_THEME, WindowControlCategory::Theme, true,
     WmCommand::None},
    {WindowControlOp::SetColorScheme, PRISM_MCP_OP_SET_COLOR_SCHEME, WindowControlCategory::Theme,
     true, WmCommand::None},
}};

constexpr std::array<CliOptionSpec, 10> kCliOptionTable = {{
    {CliOptionType::Help, PRISM_MCP_CLI_HELP_SHORT, false},
    {CliOptionType::Help, PRISM_MCP_CLI_HELP_LONG, false},
    {CliOptionType::AllowSystemWrite, PRISM_MCP_CLI_ALLOW_SYSTEM_WRITE, false},
    {CliOptionType::SvcSocket, PRISM_MCP_CLI_SVC_SOCKET, true},
    {CliOptionType::WmSocket, PRISM_MCP_CLI_WM_SOCKET, true},
    {CliOptionType::LaunchSocket, PRISM_MCP_CLI_LAUNCH_SOCKET, true},
    {CliOptionType::InspectDir, PRISM_MCP_CLI_INSPECT_DIR, true},
    {CliOptionType::CaptureSocket, PRISM_MCP_CLI_CAPTURE_SOCKET, true},
    {CliOptionType::ResourcesDir, PRISM_MCP_CLI_RESOURCES_DIR, true},
    {CliOptionType::AppId, PRISM_MCP_CLI_APP_ID, true},
}};

} // namespace

std::string_view ErrorCodeName(McpErrorCode code) noexcept
{
    for (const auto &entry : kErrorCodeTable) {
        if (entry.code == code) {
            return entry.name;
        }
    }

    return PRISM_MCP_ERR_INTERNAL;
}

McpErrorCode ErrorCodeFromServiceStatus(svc::Status status) noexcept
{
    for (const auto &entry : kServiceStatusTable) {
        if (entry.status == status) {
            return entry.code;
        }
    }

    return McpErrorCode::Unavailable;
}

std::optional<McpRpcMethod> ParseRpcMethod(std::string_view method) noexcept
{
    for (const auto &entry : kRpcMethodTable) {
        if (entry.name == method) {
            return entry.method;
        }
    }

    return std::nullopt;
}

std::optional<DynamicResourceType> ParseDynamicResource(std::string_view uri) noexcept
{
    for (const auto &entry : kDynamicResourceTable) {
        if (entry.uri == uri) {
            return entry.type;
        }
    }

    return std::nullopt;
}

std::optional<McpToolType> ParseToolType(std::string_view name) noexcept
{
    for (const auto &entry : kToolTypeTable) {
        if (entry.name == name) {
            return entry.type;
        }
    }

    return std::nullopt;
}

std::string_view ToolTypeName(McpToolType tool) noexcept
{
    for (const auto &entry : kToolTypeTable) {
        if (entry.type == tool) {
            return entry.name;
        }
    }

    return {};
}

std::string_view WmCommandName(WmCommand command) noexcept
{
    for (const auto &entry : kWmCommandTable) {
        if (entry.command == command) {
            return entry.name;
        }
    }

    return {};
}

const WindowControlOpSpec *FindWindowControlOp(std::string_view op_name) noexcept
{
    for (const auto &entry : kWindowControlOpTable) {
        if (entry.name == op_name) {
            return &entry;
        }
    }

    return nullptr;
}

const CliOptionSpec *FindCliOption(std::string_view arg) noexcept
{
    for (const auto &entry : kCliOptionTable) {
        if (entry.flag == arg) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace prism::mcp
