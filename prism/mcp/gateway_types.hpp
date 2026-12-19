#pragma once

#include "prism/mcp/provider_dto.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#define PRISM_MCP_PROTOCOL_VERSION "2024-11-05"
#define PRISM_MCP_JSONRPC_VERSION "2.0"
#define PRISM_MCP_SERVER_NAME "prism-mcp"
#define PRISM_MCP_SERVER_VERSION "0.1.0"
#define PRISM_MCP_DEFAULT_APP_ID "prism.mcp.agent"

#define PRISM_MCP_ENV_RESOURCES_DIR "PRISM_MCP_RESOURCES_DIR"
#define PRISM_MCP_ENV_PROVIDERS_DIR "PRISM_MCP_PROVIDERS_DIR"
#define PRISM_MCP_ENV_XDG_RUNTIME_DIR "XDG_RUNTIME_DIR"
#define PRISM_MCP_GATEWAY_FILENAME "gateway.json"
#define PRISM_MCP_PROVIDER_MANIFEST_FILENAME "manifest.json"
#define PRISM_MCP_PROVIDERS_SUBDIR "providers"

#define PRISM_MCP_MIME_JSON "application/json"
#define PRISM_MCP_ROLE_USER "user"
#define PRISM_MCP_CONTENT_TYPE_TEXT "text"
#define PRISM_MCP_CONTENT_TYPE_IMAGE "image"
#define PRISM_MCP_TEMPLATE_OPEN "{{"
#define PRISM_MCP_TEMPLATE_CLOSE "}}"
#define PRISM_MCP_PATH_PARENT_DIR ".."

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

#define PRISM_MCP_TRANSPORT_UDS "uds"
#define PRISM_MCP_TRANSPORT_PLUGIN "plugin"

#define PRISM_MCP_BUILTIN_READ_GUIDE "prism_read_guide"
#define PRISM_MCP_BUILTIN_GET_OVERVIEW "prism_get_overview"
#define PRISM_MCP_DEFAULT_GUIDE_TOPIC "quickstart"

#define PRISM_MCP_ERR_INVALID_ARGUMENT "invalid_argument"
#define PRISM_MCP_ERR_NOT_FOUND "not_found"
#define PRISM_MCP_ERR_UNKNOWN_TOOL "unknown_tool"
#define PRISM_MCP_ERR_INTERNAL_ERROR "internal_error"
#define PRISM_MCP_ERR_UNAVAILABLE "unavailable"

#define PRISM_MCP_CLI_HELP_SHORT "-h"
#define PRISM_MCP_CLI_HELP_LONG "--help"
#define PRISM_MCP_CLI_RESOURCES_DIR "--resources-dir"
#define PRISM_MCP_CLI_PROVIDERS_DIR "--providers-dir"
#define PRISM_MCP_CLI_CONFIG "--config"
#define PRISM_MCP_CLI_ALLOW_SYSTEM_WRITE "--allow-system-write"
#define PRISM_MCP_CLI_SVC_SOCKET "--svc-socket"
#define PRISM_MCP_CLI_WM_SOCKET "--wm-socket"
#define PRISM_MCP_CLI_LAUNCH_SOCKET "--launch-socket"
#define PRISM_MCP_CLI_INSPECT_DIR "--inspect-dir"
#define PRISM_MCP_CLI_CAPTURE_SOCKET "--capture-socket"
#define PRISM_MCP_CLI_APP_ID "--app-id"

namespace prism::mcp {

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

enum class ProviderTransportKind {
    Uds,
    Plugin,
};

enum class CliOptionType {
    Help,
    ResourcesDir,
    ProvidersDir,
    ConfigEntry,
    AllowSystemWrite,
    SvcSocket,
    WmSocket,
    LaunchSocket,
    InspectDir,
    CaptureSocket,
    AppId,
};

struct CliOptionSpec {
    std::string_view flag;
    CliOptionType type;
    bool takes_value;
};

struct GatewayConfig {
    std::filesystem::path resources_dir;
    std::filesystem::path providers_dir;
    nlohmann::json runtime_config = nlohmann::json::object();
};

struct McpErrorDetailDto {
    std::string code;
    std::string message;
    std::string fix_hint;
    bool recoverable{true};
};

struct McpToolResult {
    bool ok{false};
    std::string action;
    std::string summary;
    nlohmann::json result = nlohmann::json::object();
    bool verified{false};
    std::vector<std::string> next_suggested_tools;
    std::optional<McpErrorDetailDto> error;
    std::vector<ProviderAttachmentDto> attachments;
};

struct McpTextContentDto {
    std::string type;
    std::string text;
};

struct McpImageContentDto {
    std::string type;
    std::string data;
    std::string mimeType;
};

struct McpToolCallReplyDto {
    std::vector<nlohmann::json> content;
    bool isError{false};
};

struct McpServerInfoDto {
    std::string name;
    std::string version;
};

struct McpCapabilitiesDto {
    nlohmann::json tools = nlohmann::json::object();
    nlohmann::json resources = nlohmann::json::object();
    nlohmann::json prompts = nlohmann::json::object();
};

struct McpInitializeReplyDto {
    std::string protocolVersion;
    McpCapabilitiesDto capabilities;
    McpServerInfoDto serverInfo;
    std::string instructions;
};

struct McpPublicToolDto {
    std::string name;
    std::string description;
    nlohmann::json inputSchema = nlohmann::json::object();
};

struct McpToolsListReplyDto {
    std::vector<McpPublicToolDto> tools;
};

struct McpPublicResourceDto {
    std::string uri;
    std::string name;
    std::string description;
    std::string mimeType;
};

struct McpResourcesListReplyDto {
    std::vector<McpPublicResourceDto> resources;
};

struct McpResourceContentDto {
    std::string uri;
    std::string mimeType;
    std::string text;
};

struct McpResourcesReadReplyDto {
    std::vector<McpResourceContentDto> contents;
};

struct McpPublicPromptArgDto {
    std::string name;
    std::string description;
    bool required{false};
};

struct McpPublicPromptDto {
    std::string name;
    std::string description;
    std::vector<McpPublicPromptArgDto> arguments;
};

struct McpPromptsListReplyDto {
    std::vector<McpPublicPromptDto> prompts;
};

struct McpPromptMessageDto {
    std::string role;
    McpTextContentDto content;
};

struct McpPromptReplyDto {
    std::string description;
    std::vector<McpPromptMessageDto> messages;
};

struct JsonRpcErrorObjDto {
    int code{0};
    std::string message;
};

struct JsonRpcResultFrameDto {
    std::string jsonrpc;
    nlohmann::json id;
    nlohmann::json result;
};

struct JsonRpcErrorFrameDto {
    std::string jsonrpc;
    nlohmann::json id;
    JsonRpcErrorObjDto error;
};

struct GuideResultDto {
    std::string topic;
    std::string uri;
    std::string markdown;
};

struct ResourceSpecDto {
    std::string uri;
    std::string topic;
    std::string name;
    std::string description;
    std::string mimeType;
    std::string file;
    std::string tool;
    nlohmann::json tool_arguments = nlohmann::json::object();
};

struct PromptArgSpecDto {
    std::string name;
    std::string description;
    bool required{false};
    std::string default_value;
};

struct PromptSpecDto {
    std::string name;
    std::string description;
    std::string file;
    std::vector<PromptArgSpecDto> arguments;
};

struct ToolSpecDto {
    std::string name;
    std::string description;
    std::string summary_template;
    std::vector<std::string> next_suggested_tools;
    nlohmann::json inputSchema = nlohmann::json::object();
};

struct ErrorTemplateDto {
    std::string message_template;
    std::string fix_hint_template;
    bool recoverable{true};
};

struct GatewayManifestDto {
    std::string instructions_file;
    std::vector<ResourceSpecDto> resources;
    std::vector<PromptSpecDto> prompts;
    std::vector<ToolSpecDto> tools;
    std::map<std::string, ErrorTemplateDto> errors;
};

struct ProviderManifestDto {
    std::string id;
    bool enabled{true};
    std::string transport;
    std::string library;
    std::string socket;
    std::string config_socket_key;
    std::string transport_error_code;
    int timeout_ms{4000};
    bool supports_overview{false};
    int overview_order{100};
    std::vector<ResourceSpecDto> resources;
    std::vector<PromptSpecDto> prompts;
    std::vector<ToolSpecDto> tools;
    std::map<std::string, ErrorTemplateDto> errors;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpErrorDetailDto, code, message, fix_hint, recoverable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpTextContentDto, type, text)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpImageContentDto, type, data, mimeType)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpToolCallReplyDto, content, isError)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpServerInfoDto, name, version)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpCapabilitiesDto, tools, resources, prompts)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpInitializeReplyDto, protocolVersion, capabilities, serverInfo,
                                   instructions)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpPublicToolDto, name, description, inputSchema)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpToolsListReplyDto, tools)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpPublicResourceDto, uri, name, description, mimeType)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpResourcesListReplyDto, resources)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpResourceContentDto, uri, mimeType, text)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpResourcesReadReplyDto, contents)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpPublicPromptArgDto, name, description, required)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpPublicPromptDto, name, description, arguments)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpPromptsListReplyDto, prompts)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpPromptMessageDto, role, content)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(McpPromptReplyDto, description, messages)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(JsonRpcErrorObjDto, code, message)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(JsonRpcResultFrameDto, jsonrpc, id, result)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(JsonRpcErrorFrameDto, jsonrpc, id, error)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(GuideResultDto, topic, uri, markdown)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ResourceSpecDto, uri, topic, name, description,
                                                mimeType, file, tool, tool_arguments)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PromptArgSpecDto, name, description, required,
                                                default_value)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PromptSpecDto, name, description, file, arguments)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ToolSpecDto, name, description, summary_template,
                                                next_suggested_tools, inputSchema)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ErrorTemplateDto, message_template,
                                                fix_hint_template, recoverable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GatewayManifestDto, instructions_file, resources,
                                                prompts, tools, errors)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ProviderManifestDto, id, enabled, transport,
                                                library, socket, config_socket_key,
                                                transport_error_code, timeout_ms, supports_overview,
                                                overview_order, resources, prompts, tools, errors)

inline void to_json(nlohmann::json &j, const McpToolResult &res)
{
    j = nlohmann::json{
        {"ok", res.ok},
        {"action", res.action},
        {"summary", res.summary},
        {"result", res.result},
        {"verified", res.verified},
        {"next_suggested_tools", res.next_suggested_tools},
    };
    if (res.error) {
        j["error"] = *res.error;
    }
}

std::optional<McpRpcMethod> ParseRpcMethod(std::string_view method) noexcept;
std::optional<ProviderTransportKind> ParseTransportKind(std::string_view transport) noexcept;
const CliOptionSpec *FindCliOption(std::string_view flag) noexcept;

} // namespace prism::mcp
