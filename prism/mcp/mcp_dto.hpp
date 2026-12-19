#pragma once

#include "prism/lumen/host_inspect.hpp"

#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace prism::mcp {

// ---------------------------------------------------------------------------
// External catalog.json DTOs (tools, resources, prompts, error templates)
// ---------------------------------------------------------------------------

struct ResourceSpecDto {
    std::string uri;
    std::string topic;
    std::string name;
    std::string description;
    std::string mimeType;
    std::string file;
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

struct McpCatalogDto {
    std::string instructions_file;
    std::vector<ResourceSpecDto> resources;
    std::vector<PromptSpecDto> prompts;
    std::vector<ToolSpecDto> tools;
    std::map<std::string, ErrorTemplateDto> errors;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ResourceSpecDto, uri, topic, name, description,
                                                mimeType, file)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PromptArgSpecDto, name, description, required,
                                                default_value)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PromptSpecDto, name, description, file, arguments)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ToolSpecDto, name, description, summary_template,
                                                next_suggested_tools, inputSchema)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ErrorTemplateDto, message_template,
                                                fix_hint_template, recoverable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpCatalogDto, instructions_file, resources,
                                                prompts, tools, errors)

// ---------------------------------------------------------------------------
// MCP protocol wire DTOs (JSON-RPC 2.0 + MCP list/read/call shapes)
// ---------------------------------------------------------------------------

struct McpPublicResourceDto {
    std::string uri;
    std::string name;
    std::string description;
    std::string mimeType;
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

struct McpPublicToolDto {
    std::string name;
    std::string description;
    nlohmann::json inputSchema = nlohmann::json::object();
};

struct McpTextContentDto {
    std::string type{"text"};
    std::string text;
};

struct McpImageContentDto {
    std::string type{"image"};
    std::string data;
    std::string mimeType;
};

struct McpResourceContentDto {
    std::string uri;
    std::string mimeType;
    std::string text;
};

struct McpPromptMessageDto {
    std::string role{"user"};
    McpTextContentDto content;
};

struct McpPromptReplyDto {
    std::string description;
    std::vector<McpPromptMessageDto> messages;
};

struct McpToolCallReplyDto {
    std::vector<nlohmann::json> content;
    bool isError{false};
};

struct McpListChangedCapDto {
    bool listChanged{false};
};

struct McpResourcesCapDto {
    bool subscribe{false};
    bool listChanged{false};
};

struct McpCapabilitiesDto {
    McpListChangedCapDto tools;
    McpResourcesCapDto resources;
    McpListChangedCapDto prompts;
};

struct McpServerInfoDto {
    std::string name;
    std::string version;
};

struct McpInitializeReplyDto {
    std::string protocolVersion;
    McpCapabilitiesDto capabilities;
    McpServerInfoDto serverInfo;
    std::string instructions;
};

struct McpToolsListReplyDto {
    std::vector<McpPublicToolDto> tools;
};

struct McpResourcesListReplyDto {
    std::vector<McpPublicResourceDto> resources;
};

struct McpResourcesReadReplyDto {
    std::vector<McpResourceContentDto> contents;
};

struct McpPromptsListReplyDto {
    std::vector<McpPublicPromptDto> prompts;
};

struct McpListServicesArgsDto {
    bool include_methods{true};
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

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpPublicResourceDto, uri, name, description,
                                                mimeType)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpPublicPromptArgDto, name, description, required)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpPublicPromptDto, name, description, arguments)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpPublicToolDto, name, description, inputSchema)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpTextContentDto, type, text)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpImageContentDto, type, data, mimeType)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpResourceContentDto, uri, mimeType, text)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpPromptMessageDto, role, content)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpPromptReplyDto, description, messages)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpToolCallReplyDto, content, isError)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpListChangedCapDto, listChanged)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpResourcesCapDto, subscribe, listChanged)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpCapabilitiesDto, tools, resources, prompts)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpServerInfoDto, name, version)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpInitializeReplyDto, protocolVersion,
                                                capabilities, serverInfo, instructions)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpToolsListReplyDto, tools)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpResourcesListReplyDto, resources)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpResourcesReadReplyDto, contents)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpPromptsListReplyDto, prompts)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpListServicesArgsDto, include_methods)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(JsonRpcErrorObjDto, code, message)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(JsonRpcResultFrameDto, jsonrpc, id, result)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(JsonRpcErrorFrameDto, jsonrpc, id, error)

// ---------------------------------------------------------------------------
// Unified Tool Result Envelope & Tool Payload DTOs
// ---------------------------------------------------------------------------

struct McpErrorDetailDto {
    std::string code;
    std::string message;
    bool recoverable{true};
    std::string fix_hint;
};

struct McpImageAttachment {
    std::string mime_type;
    std::string data_base64;
};

struct McpToolResult {
    bool ok{false};
    std::string action;
    std::string summary;
    bool verified{false};
    nlohmann::json result = nlohmann::json::object();
    std::vector<std::string> next_suggested_tools;
    std::optional<McpErrorDetailDto> error;
    std::optional<McpImageAttachment> image_attachment;
};

struct GuideResultDto {
    std::string topic;
    std::string uri;
    std::string markdown;
};

struct WmOverviewDto {
    bool connected{false};
    nlohmann::json outputs = nlohmann::json::object();
    nlohmann::json tree = nlohmann::json::object();
    nlohmann::json status = nlohmann::json::object();
    std::string error;
};

struct RunningAppSummaryDto {
    std::uint64_t instance_id{0};
    std::string app_id;
    std::string app_name;
    std::uint32_t pid{0};
    std::uint64_t ir_generation{0};
    std::uint64_t state_revision{0};
    std::size_t slot_count{0};
    std::size_t action_count{0};
    std::size_t semantic_node_count{0};
};

struct ThemeOverviewDto {
    bool connected{false};
    std::string id;
    std::string name;
    std::string color_scheme;
    std::uint64_t generation{0};
};

struct DaemonOverviewDto {
    bool connected{false};
    std::string agent_app_id;
    bool allow_system_write{false};
    std::size_t service_count{0};
    nlohmann::json services = nlohmann::json::array();
    std::string error;
};

struct OverviewResultDto {
    WmOverviewDto wm;
    ThemeOverviewDto theme;
    DaemonOverviewDto daemon;
    nlohmann::json installed_apps = nlohmann::json::array();
    std::vector<RunningAppSummaryDto> running_apps;
};

struct ServiceListResultDto {
    nlohmann::json services = nlohmann::json::array();
};

struct WindowTreeResultDto {
    nlohmann::json outputs = nlohmann::json::object();
    nlohmann::json tree = nlohmann::json::object();
};

struct SystemInfoResultDto {
    nlohmann::json info = nlohmann::json::object();
    nlohmann::json telemetry = nlohmann::json::object();
};

struct LaunchAppResultDto {
    std::string app_id;
    std::uint64_t instance_id{0};
    std::uint32_t pid{0};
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

struct SettingsWriteResultDto {
    nlohmann::json written = nlohmann::json::object();
    nlohmann::json readback = nlohmann::json::object();
};

struct LumenValidateResultDto {
    nlohmann::json report = nlohmann::json::object();
    std::vector<lumen::HostSlotSnapshotDto> slots;
    std::vector<lumen::HostActionMetaDto> actions;
};

struct InvokeAppActionResultDto {
    std::string app_id;
    std::uint64_t instance_id{0};
    std::string action;
    std::uint64_t before_revision{0};
    std::uint64_t after_revision{0};
    bool state_changed{false};
    lumen::HostInspectReplyDto snapshot;
};

struct LumenHotReloadResultDto {
    std::string app_id;
    std::uint64_t instance_id{0};
    std::uint64_t before_ir_generation{0};
    std::uint64_t after_ir_generation{0};
    bool reloaded{false};
    lumen::HostInspectReplyDto snapshot;
};

struct ScreenshotResultDto {
    std::string output_name;
    std::string delivery;
    std::string format;
    std::string file_path;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t native_width{0};
    std::uint32_t native_height{0};
    std::size_t encoded_bytes{0};
    std::uint64_t capture_ms{0};
    std::uint64_t encode_ms{0};
    std::uint64_t total_ms{0};
    bool coalesced{false};
    bool jpeg_available{false};
    std::string mime_type;
    bool image_included{false};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(McpErrorDetailDto, code, message, recoverable,
                                                fix_hint)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GuideResultDto, topic, uri, markdown)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmOverviewDto, connected, outputs, tree, status,
                                                error)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RunningAppSummaryDto, instance_id, app_id, app_name,
                                                pid, ir_generation, state_revision, slot_count,
                                                action_count, semantic_node_count)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ThemeOverviewDto, connected, id, name, color_scheme,
                                                generation)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DaemonOverviewDto, connected, agent_app_id,
                                                allow_system_write, service_count, services, error)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OverviewResultDto, wm, theme, daemon,
                                                installed_apps, running_apps)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ServiceListResultDto, services)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WindowTreeResultDto, outputs, tree)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SystemInfoResultDto, info, telemetry)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LaunchAppResultDto, app_id, instance_id, pid,
                                                milestone, launch_ms, detail, window_tree)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ThemeControlResultDto, status, generation, id, name,
                                                color_scheme)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WmCommandResultDto, command, wm_reply)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SettingsWriteResultDto, written, readback)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LumenValidateResultDto, report, slots, actions)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(InvokeAppActionResultDto, app_id, instance_id,
                                                action, before_revision, after_revision,
                                                state_changed, snapshot)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LumenHotReloadResultDto, app_id, instance_id,
                                                before_ir_generation, after_ir_generation, reloaded,
                                                snapshot)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ScreenshotResultDto, output_name, delivery, format,
                                                file_path, width, height, native_width,
                                                native_height, encoded_bytes, capture_ms, encode_ms,
                                                total_ms, coalesced, jpeg_available, mime_type,
                                                image_included)

inline void to_json(nlohmann::json &j, const McpToolResult &outcome)
{
    j = nlohmann::json{
        {"ok", outcome.ok},
        {"action", outcome.action},
        {"summary", outcome.summary},
        {"verified", outcome.verified},
    };

    if (outcome.ok) {
        j["result"] = outcome.result;
        if (!outcome.next_suggested_tools.empty()) {
            j["next_suggested_tools"] = outcome.next_suggested_tools;
        }
        return;
    }

    if (outcome.error) {
        j["error"] = *outcome.error;
    }
}

} // namespace prism::mcp
