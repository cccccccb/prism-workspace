#pragma once

#include "prism/svc/contracts.hpp"

#include <optional>
#include <string_view>

// ---------------------------------------------------------------------------
// Server metadata & environment
// ---------------------------------------------------------------------------

#define PRISM_MCP_PROTOCOL_VERSION "2024-11-05"
#define PRISM_MCP_JSONRPC_VERSION "2.0"
#define PRISM_MCP_SERVER_NAME "prism-mcp"
#define PRISM_MCP_SERVER_VERSION "0.1.0"
#define PRISM_MCP_DEFAULT_APP_ID "prism.mcp.agent"

#define PRISM_MCP_ENV_WM_SOCKET "PRISMSOCK"
#define PRISM_MCP_ENV_XDG_RUNTIME_DIR "XDG_RUNTIME_DIR"
#define PRISM_MCP_ENV_RESOURCES_DIR "PRISM_MCP_RESOURCES_DIR"
#define PRISM_MCP_DEFAULT_WM_SOCKET_NAME "prism-ipc.sock"
#define PRISM_MCP_CATALOG_FILENAME "catalog.json"

#define PRISM_MCP_MIME_JSON "application/json"
#define PRISM_MCP_ROLE_USER "user"
#define PRISM_MCP_CONTENT_TYPE_TEXT "text"
#define PRISM_MCP_CONTENT_TYPE_IMAGE "image"
#define PRISM_MCP_TEMPLATE_OPEN "{{"
#define PRISM_MCP_TEMPLATE_CLOSE "}}"
#define PRISM_MCP_PATH_PARENT_DIR ".."

// ---------------------------------------------------------------------------
// JSON-RPC / MCP methods & wire keys
// ---------------------------------------------------------------------------

#define PRISM_MCP_METHOD_INITIALIZE "initialize"
#define PRISM_MCP_METHOD_INITIALIZED "notifications/initialized"
#define PRISM_MCP_METHOD_PING "ping"
#define PRISM_MCP_METHOD_TOOLS_LIST "tools/list"
#define PRISM_MCP_METHOD_TOOLS_CALL "tools/call"
#define PRISM_MCP_METHOD_RESOURCES_LIST "resources/list"
#define PRISM_MCP_METHOD_RESOURCES_READ "resources/read"
#define PRISM_MCP_METHOD_PROMPTS_LIST "prompts/list"
#define PRISM_MCP_METHOD_PROMPTS_GET "prompts/get"

#define PRISM_MCP_RPC_KEY_METHOD "method"
#define PRISM_MCP_RPC_KEY_ID "id"
#define PRISM_MCP_RPC_KEY_PARAMS "params"
#define PRISM_MCP_RPC_KEY_NAME "name"
#define PRISM_MCP_RPC_KEY_ARGUMENTS "arguments"
#define PRISM_MCP_RPC_KEY_URI "uri"

// ---------------------------------------------------------------------------
// Dynamic resource URIs
// ---------------------------------------------------------------------------

#define PRISM_MCP_URI_DESKTOP_STATE "prism://desktop/state"
#define PRISM_MCP_URI_SERVICES_CATALOG "prism://services/catalog"

// ---------------------------------------------------------------------------
// Tool names
// ---------------------------------------------------------------------------

#define PRISM_MCP_TOOL_READ_GUIDE "prism_read_guide"
#define PRISM_MCP_TOOL_GET_OVERVIEW "prism_get_overview"
#define PRISM_MCP_TOOL_LIST_SERVICES "prism_list_services"
#define PRISM_MCP_TOOL_GET_WINDOW_TREE "prism_get_window_tree"
#define PRISM_MCP_TOOL_SYSTEM_INFO "prism_system_info"
#define PRISM_MCP_TOOL_LAUNCH_APP "prism_launch_app"
#define PRISM_MCP_TOOL_WINDOW_CONTROL "prism_window_control"
#define PRISM_MCP_TOOL_SETTINGS_GET "prism_settings_get"
#define PRISM_MCP_TOOL_SETTINGS_SET "prism_settings_set"
#define PRISM_MCP_TOOL_FS_LIST "prism_fs_list"
#define PRISM_MCP_TOOL_FS_READ "prism_fs_read"
#define PRISM_MCP_TOOL_FS_WRITE "prism_fs_write"
#define PRISM_MCP_TOOL_LUMEN_VALIDATE "prism_lumen_validate"
#define PRISM_MCP_TOOL_CALL_SERVICE "prism_call_service"
#define PRISM_MCP_TOOL_INSPECT_APP_UI "prism_inspect_app_ui"
#define PRISM_MCP_TOOL_INVOKE_APP_ACTION "prism_invoke_app_action"
#define PRISM_MCP_TOOL_LUMEN_HOT_RELOAD "prism_lumen_hot_reload"
#define PRISM_MCP_TOOL_CAPTURE_SCREENSHOT "prism_capture_screenshot"

// ---------------------------------------------------------------------------
// Window control ops & WM IPC commands
// ---------------------------------------------------------------------------

#define PRISM_MCP_OP_FOCUS "focus"
#define PRISM_MCP_OP_SWAP "swap"
#define PRISM_MCP_OP_WORKSPACE "workspace"
#define PRISM_MCP_OP_MOVE_WORKSPACE "move_workspace"
#define PRISM_MCP_OP_LAYOUT "layout"
#define PRISM_MCP_OP_FOLD "fold"
#define PRISM_MCP_OP_FULLSCREEN "fullscreen"
#define PRISM_MCP_OP_CLOSE "close"
#define PRISM_MCP_OP_GET_THEME "get_theme"
#define PRISM_MCP_OP_SET_THEME "set_theme"
#define PRISM_MCP_OP_SET_COLOR_SCHEME "set_color_scheme"

#define PRISM_MCP_WM_CMD_GET_OUTPUTS "get_outputs"
#define PRISM_MCP_WM_CMD_GET_TREE "get_tree"
#define PRISM_MCP_WM_CMD_GET_STATUS "get_status"
#define PRISM_MCP_WM_CMD_FOCUS "focus"
#define PRISM_MCP_WM_CMD_SWAP "swap"
#define PRISM_MCP_WM_CMD_WORKSPACE "workspace"
#define PRISM_MCP_WM_CMD_MOVE_WORKSPACE "move_workspace"
#define PRISM_MCP_WM_CMD_LAYOUT "layout"
#define PRISM_MCP_WM_CMD_FOLD "fold"
#define PRISM_MCP_WM_CMD_FULLSCREEN "fullscreen"
#define PRISM_MCP_WM_CMD_CLOSE "close"

// ---------------------------------------------------------------------------
// CLI flags
// ---------------------------------------------------------------------------

#define PRISM_MCP_CLI_HELP_SHORT "-h"
#define PRISM_MCP_CLI_HELP_LONG "--help"
#define PRISM_MCP_CLI_ALLOW_SYSTEM_WRITE "--allow-system-write"
#define PRISM_MCP_CLI_SVC_SOCKET "--svc-socket"
#define PRISM_MCP_CLI_WM_SOCKET "--wm-socket"
#define PRISM_MCP_CLI_LAUNCH_SOCKET "--launch-socket"
#define PRISM_MCP_CLI_INSPECT_DIR "--inspect-dir"
#define PRISM_MCP_CLI_CAPTURE_SOCKET "--capture-socket"
#define PRISM_MCP_CLI_RESOURCES_DIR "--resources-dir"
#define PRISM_MCP_CLI_APP_ID "--app-id"

// ---------------------------------------------------------------------------
// Tool argument keys, defaults, payload keys & template variables
// ---------------------------------------------------------------------------

#define PRISM_MCP_ARG_TOPIC "topic"
#define PRISM_MCP_ARG_INCLUDE_METHODS "include_methods"
#define PRISM_MCP_ARG_APP_ID "app_id"
#define PRISM_MCP_ARG_NEW_INSTANCE "new_instance"
#define PRISM_MCP_ARG_OP "op"
#define PRISM_MCP_ARG_VALUE "value"
#define PRISM_MCP_ARG_KEY "key"
#define PRISM_MCP_ARG_VALUE_JSON "value_json"
#define PRISM_MCP_ARG_PATH "path"
#define PRISM_MCP_ARG_CONTENT "content"
#define PRISM_MCP_ARG_SOURCE "source"
#define PRISM_MCP_ARG_FILE_PATH "file_path"
#define PRISM_MCP_ARG_URI "uri"
#define PRISM_MCP_ARG_SERVICE_ID "service_id"
#define PRISM_MCP_ARG_METHOD_ID "method_id"
#define PRISM_MCP_ARG_PAYLOAD "payload"
#define PRISM_MCP_ARG_INSTANCE_ID "instance_id"
#define PRISM_MCP_ARG_ACTION "action"
#define PRISM_MCP_ARG_ARGS "args"
#define PRISM_MCP_ARG_OUTPUT "output"
#define PRISM_MCP_ARG_MAX_WIDTH "max_width"
#define PRISM_MCP_ARG_DELIVERY "delivery"
#define PRISM_MCP_ARG_FORMAT "format"
#define PRISM_MCP_ARG_JPEG_QUALITY "jpeg_quality"
#define PRISM_MCP_ARG_OVERLAY_CURSOR "overlay_cursor"

#define PRISM_MCP_DEFAULT_GUIDE_TOPIC "quickstart"
#define PRISM_MCP_DEFAULT_FS_PATH "."
#define PRISM_MCP_DEFAULT_LUMEN_URI "<mcp>"

#define PRISM_MCP_VAR_TOPIC "topic"
#define PRISM_MCP_VAR_WM_STATE "wm_state"
#define PRISM_MCP_VAR_DAEMON_STATE "daemon_state"
#define PRISM_MCP_VAR_SERVICE_COUNT "service_count"
#define PRISM_MCP_VAR_APP_COUNT "app_count"
#define PRISM_MCP_VAR_APP_ID "app_id"
#define PRISM_MCP_VAR_INSTANCE_ID "instance_id"
#define PRISM_MCP_VAR_PID "pid"
#define PRISM_MCP_VAR_MILESTONE "milestone"
#define PRISM_MCP_VAR_COMMAND "command"
#define PRISM_MCP_VAR_KEY "key"
#define PRISM_MCP_VAR_FOUND "found"
#define PRISM_MCP_VAR_PATH "path"
#define PRISM_MCP_VAR_BYTES_WRITTEN "bytes_written"
#define PRISM_MCP_VAR_LINE "line"
#define PRISM_MCP_VAR_COLUMN "column"
#define PRISM_MCP_VAR_SERVICE_ID "service_id"
#define PRISM_MCP_VAR_METHOD_ID "method_id"
#define PRISM_MCP_VAR_DETAIL "detail"
#define PRISM_MCP_VAR_AGENT_APP_ID "agent_app_id"
#define PRISM_MCP_VAR_NODE_COUNT "node_count"
#define PRISM_MCP_VAR_SLOT_COUNT "slot_count"
#define PRISM_MCP_VAR_ACTION_COUNT "action_count"
#define PRISM_MCP_VAR_ACTION "action"
#define PRISM_MCP_VAR_STATE_REV "state_revision"
#define PRISM_MCP_VAR_RUNNING_APP_COUNT "running_app_count"
#define PRISM_MCP_VAR_IR_GEN "ir_generation"
#define PRISM_MCP_VAR_OUTPUT_NAME "output_name"
#define PRISM_MCP_VAR_WIDTH "width"
#define PRISM_MCP_VAR_HEIGHT "height"
#define PRISM_MCP_VAR_PNG_BYTES "png_bytes"
#define PRISM_MCP_VAR_CAPTURE_MS "capture_ms"
#define PRISM_MCP_VAR_DELIVERY "delivery"
#define PRISM_MCP_VAR_FORMAT "format"
#define PRISM_MCP_VAR_FILE_PATH "file_path"

#define PRISM_MCP_STATE_CONNECTED "connected"
#define PRISM_MCP_STATE_OFFLINE "offline"
#define PRISM_MCP_BOOL_TRUE "true"
#define PRISM_MCP_BOOL_FALSE "false"

#define PRISM_MCP_KEY_SERVICES "services"
#define PRISM_MCP_KEY_SERVICE_ID "service_id"
#define PRISM_MCP_KEY_APPS "apps"
#define PRISM_MCP_KEY_FOUND "found"
#define PRISM_MCP_KEY_BYTES_WRITTEN "bytes_written"
#define PRISM_MCP_KEY_DETAIL "detail"
#define PRISM_MCP_KEY_STATUS "status"
#define PRISM_MCP_KEY_MESSAGE "message"
#define PRISM_MCP_KEY_WAYLAND_SOCKET "wayland_socket"
#define PRISM_MCP_WM_STATUS_ERROR "error"

// ---------------------------------------------------------------------------
// Error codes
// ---------------------------------------------------------------------------

#define PRISM_MCP_ERR_INVALID_ARGUMENT "invalid_argument"
#define PRISM_MCP_ERR_NOT_FOUND "not_found"
#define PRISM_MCP_ERR_PERMISSION_DENIED "permission_denied"
#define PRISM_MCP_ERR_UNAVAILABLE "unavailable"
#define PRISM_MCP_ERR_TIMEOUT "timeout"
#define PRISM_MCP_ERR_WM_UNAVAILABLE "wm_unavailable"
#define PRISM_MCP_ERR_WM_COMMAND_FAILED "wm_command_failed"
#define PRISM_MCP_ERR_LAUNCH_FAILED "launch_failed"
#define PRISM_MCP_ERR_THEME_REJECTED "theme_rejected"
#define PRISM_MCP_ERR_COMPILE_ERROR "compile_error"
#define PRISM_MCP_ERR_APP_INSPECT_UNAVAILABLE "app_inspect_unavailable"
#define PRISM_MCP_ERR_ACTION_FAILED "action_failed"
#define PRISM_MCP_ERR_HOT_RELOAD_FAILED "hot_reload_failed"
#define PRISM_MCP_ERR_SCREENSHOT_FAILED "screenshot_failed"
#define PRISM_MCP_ERR_UNKNOWN_TOOL "unknown_tool"
#define PRISM_MCP_ERR_INTERNAL "internal_error"

namespace prism::mcp {

enum class McpErrorCode {
    InvalidArgument,
    NotFound,
    PermissionDenied,
    Unavailable,
    Timeout,
    WmUnavailable,
    WmCommandFailed,
    LaunchFailed,
    ThemeRejected,
    CompileError,
    AppInspectUnavailable,
    ActionFailed,
    HotReloadFailed,
    ScreenshotFailed,
    UnknownTool,
    InternalError,
};

enum class McpRpcMethod {
    Initialize,
    Initialized,
    Ping,
    ToolsList,
    ToolsCall,
    ResourcesList,
    ResourcesRead,
    PromptsList,
    PromptsGet,
};

enum class DynamicResourceType {
    DesktopState,
    ServicesCatalog,
};

enum class McpToolType {
    ReadGuide,
    GetOverview,
    ListServices,
    GetWindowTree,
    SystemInfo,
    LaunchApp,
    WindowControl,
    SettingsGet,
    SettingsSet,
    FsList,
    FsRead,
    FsWrite,
    LumenValidate,
    CallService,
    InspectAppUi,
    InvokeAppAction,
    LumenHotReload,
    CaptureScreenshot,
};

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
};

enum class WindowControlOp {
    Focus,
    Swap,
    Workspace,
    MoveWorkspace,
    Layout,
    Fold,
    Fullscreen,
    Close,
    GetTheme,
    SetTheme,
    SetColorScheme,
};

enum class WindowControlCategory {
    WmDirect,
    Theme,
};

struct WindowControlOpSpec {
    WindowControlOp op;
    std::string_view name;
    WindowControlCategory category;
    bool requires_value;
    WmCommand wm_command;
};

enum class CliOptionType {
    Help,
    AllowSystemWrite,
    SvcSocket,
    WmSocket,
    LaunchSocket,
    InspectDir,
    CaptureSocket,
    ResourcesDir,
    AppId,
};

struct CliOptionSpec {
    CliOptionType type;
    std::string_view flag;
    bool takes_value;
};

std::string_view ErrorCodeName(McpErrorCode code) noexcept;
McpErrorCode ErrorCodeFromServiceStatus(svc::Status status) noexcept;

std::optional<McpRpcMethod> ParseRpcMethod(std::string_view method) noexcept;
std::optional<DynamicResourceType> ParseDynamicResource(std::string_view uri) noexcept;

std::optional<McpToolType> ParseToolType(std::string_view name) noexcept;
std::string_view ToolTypeName(McpToolType tool) noexcept;

std::string_view WmCommandName(WmCommand command) noexcept;
const WindowControlOpSpec *FindWindowControlOp(std::string_view op_name) noexcept;
const CliOptionSpec *FindCliOption(std::string_view arg) noexcept;

} // namespace prism::mcp
