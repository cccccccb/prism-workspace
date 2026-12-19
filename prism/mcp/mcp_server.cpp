#include "mcp_server.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace prism::mcp {

namespace {

constexpr int kJsonRpcParseError = -32700;
constexpr int kJsonRpcInvalidRequest = -32600;
constexpr int kJsonRpcMethodNotFound = -32601;
constexpr int kJsonRpcInvalidParams = -32602;
constexpr int kJsonRpcInternalError = -32603;

nlohmann::json MakeRpcResult(const nlohmann::json &id, nlohmann::json result)
{
    return nlohmann::json(JsonRpcResultFrameDto{PRISM_MCP_JSONRPC_VERSION, id, std::move(result)});
}

nlohmann::json MakeRpcError(const nlohmann::json &id, int code, std::string message)
{
    return nlohmann::json(
        JsonRpcErrorFrameDto{PRISM_MCP_JSONRPC_VERSION, id, {code, std::move(message)}});
}

void TrimTrailingCr(std::string &line) noexcept
{
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
}

} // namespace

McpServer::McpServer(GatewayConfig config)
    : manifest_(config.resources_dir, config.providers_dir),
      router_(manifest_, config.runtime_config)
{
}

nlohmann::json McpServer::HandleInitialize(const nlohmann::json &)
{
    McpInitializeReplyDto reply;
    reply.protocolVersion = PRISM_MCP_PROTOCOL_VERSION;
    reply.serverInfo = {PRISM_MCP_SERVER_NAME, PRISM_MCP_SERVER_VERSION};
    reply.instructions = manifest_.LoadInstructions();
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandlePing(const nlohmann::json &)
{
    return nlohmann::json::object();
}

nlohmann::json McpServer::HandleToolsList(const nlohmann::json &)
{
    const McpToolsListReplyDto reply{manifest_.PublicTools()};
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandleToolsCall(const nlohmann::json &params)
{
    if (!params.is_object() || !params.contains(PRISM_MCP_RPC_KEY_NAME) ||
        !params[PRISM_MCP_RPC_KEY_NAME].is_string()) {
        throw std::invalid_argument("tools/call requires string 'name'");
    }

    const std::string name = params[PRISM_MCP_RPC_KEY_NAME].get<std::string>();
    const nlohmann::json arguments = params.contains(PRISM_MCP_RPC_KEY_ARGUMENTS)
                                         ? params[PRISM_MCP_RPC_KEY_ARGUMENTS]
                                         : nlohmann::json::object();

    McpToolResult outcome = router_.Execute(name, arguments);
    McpToolCallReplyDto reply;
    reply.isError = !outcome.ok;
    reply.content.push_back(nlohmann::json(
        McpTextContentDto{PRISM_MCP_CONTENT_TYPE_TEXT, nlohmann::json(outcome).dump(2)}));

    if (outcome.ok) {
        for (auto &attachment : outcome.attachments) {
            if (attachment.type == kAttachmentTypeImage && !attachment.data_base64.empty()) {
                reply.content.push_back(nlohmann::json(McpImageContentDto{
                    PRISM_MCP_CONTENT_TYPE_IMAGE, std::move(attachment.data_base64),
                    std::move(attachment.mime_type)}));
            }
        }
    }

    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandleResourcesList(const nlohmann::json &)
{
    const McpResourcesListReplyDto reply{manifest_.PublicResources()};
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandleResourcesRead(const nlohmann::json &params)
{
    if (!params.is_object() || !params.contains(PRISM_MCP_RPC_KEY_URI) ||
        !params[PRISM_MCP_RPC_KEY_URI].is_string()) {
        throw std::invalid_argument("resources/read requires string 'uri'");
    }

    const std::string uri = params[PRISM_MCP_RPC_KEY_URI].get<std::string>();
    const auto *entry = manifest_.FindResourceByUri(uri);
    if (!entry) {
        throw std::invalid_argument("Unknown resource URI: " + uri);
    }

    if (!entry->spec.file.empty()) {
        const auto text = manifest_.ReadConfinedFile(entry->base_dir, entry->spec.file);
        if (!text) {
            throw std::invalid_argument("Resource file missing: " + entry->spec.file);
        }

        const McpResourcesReadReplyDto reply{{{uri, entry->spec.mimeType, *text}}};
        return nlohmann::json(reply);
    }

    if (!entry->spec.tool.empty()) {
        const McpToolResult outcome = router_.Execute(entry->spec.tool, entry->spec.tool_arguments);
        const std::string mime =
            entry->spec.mimeType.empty() ? std::string(PRISM_MCP_MIME_JSON) : entry->spec.mimeType;
        const McpResourcesReadReplyDto reply{{{uri, mime, nlohmann::json(outcome).dump(2)}}};
        return nlohmann::json(reply);
    }

    throw std::invalid_argument("Resource has neither 'file' nor 'tool' binding: " + uri);
}

nlohmann::json McpServer::HandlePromptsList(const nlohmann::json &)
{
    const McpPromptsListReplyDto reply{manifest_.PublicPrompts()};
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandlePromptsGet(const nlohmann::json &params)
{
    if (!params.is_object() || !params.contains(PRISM_MCP_RPC_KEY_NAME) ||
        !params[PRISM_MCP_RPC_KEY_NAME].is_string()) {
        throw std::invalid_argument("prompts/get requires string 'name'");
    }

    const std::string name = params[PRISM_MCP_RPC_KEY_NAME].get<std::string>();
    const nlohmann::json arguments = params.contains(PRISM_MCP_RPC_KEY_ARGUMENTS)
                                         ? params[PRISM_MCP_RPC_KEY_ARGUMENTS]
                                         : nlohmann::json::object();

    const auto rendered = manifest_.RenderPrompt(name, arguments);
    if (!rendered) {
        throw std::invalid_argument("Unknown prompt name: " + name);
    }

    return nlohmann::json(*rendered);
}

std::optional<nlohmann::json> McpServer::HandleMessage(const nlohmann::json &request)
{
    if (!request.is_object() || !request.contains(PRISM_MCP_RPC_KEY_METHOD) ||
        !request[PRISM_MCP_RPC_KEY_METHOD].is_string()) {
        return MakeRpcError(nullptr, kJsonRpcInvalidRequest, "Missing JSON-RPC 'method'");
    }

    const bool has_id =
        request.contains(PRISM_MCP_RPC_KEY_ID) && !request[PRISM_MCP_RPC_KEY_ID].is_null();
    const nlohmann::json id = has_id ? request[PRISM_MCP_RPC_KEY_ID] : nlohmann::json(nullptr);
    const std::string method_str = request[PRISM_MCP_RPC_KEY_METHOD].get<std::string>();
    const nlohmann::json params = request.contains(PRISM_MCP_RPC_KEY_PARAMS)
                                      ? request[PRISM_MCP_RPC_KEY_PARAMS]
                                      : nlohmann::json::object();

    const auto method = ParseRpcMethod(method_str);
    if (!has_id || method == McpRpcMethod::Initialized) {
        return std::nullopt;
    }

    if (!method) {
        return MakeRpcError(id, kJsonRpcMethodNotFound, "Method not found: " + method_str);
    }

    using HandlerFn = nlohmann::json (McpServer::*)(const nlohmann::json &);

    struct RouteEntry {
        McpRpcMethod method;
        HandlerFn handler;
    };

    static constexpr std::array<RouteEntry, 8> kRoutes = {{
        {McpRpcMethod::Initialize, &McpServer::HandleInitialize},
        {McpRpcMethod::Ping, &McpServer::HandlePing},
        {McpRpcMethod::ToolsList, &McpServer::HandleToolsList},
        {McpRpcMethod::ToolsCall, &McpServer::HandleToolsCall},
        {McpRpcMethod::ResourcesList, &McpServer::HandleResourcesList},
        {McpRpcMethod::ResourcesRead, &McpServer::HandleResourcesRead},
        {McpRpcMethod::PromptsList, &McpServer::HandlePromptsList},
        {McpRpcMethod::PromptsGet, &McpServer::HandlePromptsGet},
    }};

    try {
        for (const auto &route : kRoutes) {
            if (route.method == *method) {
                return MakeRpcResult(id, (this->*route.handler)(params));
            }
        }
        return MakeRpcError(id, kJsonRpcMethodNotFound, "Method not found: " + method_str);
    } catch (const std::invalid_argument &error) {
        return MakeRpcError(id, kJsonRpcInvalidParams, error.what());
    } catch (const std::exception &error) {
        return MakeRpcError(id, kJsonRpcInternalError, error.what());
    }
}

int McpServer::RunStdio()
{
    std::string line;
    while (std::getline(std::cin, line)) {
        TrimTrailingCr(line);
        if (line.empty()) {
            continue;
        }

        const auto parsed = nlohmann::json::parse(line, nullptr, false);
        if (parsed.is_discarded()) {
            std::cout << MakeRpcError(nullptr, kJsonRpcParseError, "Invalid JSON payload").dump()
                      << '\n'
                      << std::flush;
            continue;
        }

        if (const auto response = HandleMessage(parsed)) {
            std::cout << response->dump() << '\n' << std::flush;
        }
    }

    return 0;
}

} // namespace prism::mcp
