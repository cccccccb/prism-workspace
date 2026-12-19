#include "mcp_protocol.hpp"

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

static nlohmann::json MakeRpcResult(const nlohmann::json &id, nlohmann::json result)
{
    return nlohmann::json(JsonRpcResultFrameDto{PRISM_MCP_JSONRPC_VERSION, id, std::move(result)});
}

static nlohmann::json MakeRpcError(const nlohmann::json &id, int code, std::string message)
{
    return nlohmann::json(
        JsonRpcErrorFrameDto{PRISM_MCP_JSONRPC_VERSION, id, {code, std::move(message)}});
}

static void TrimTrailingCr(std::string &line) noexcept
{
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
}

} // namespace

McpServer::McpServer(McpConfig config)
    : catalog_(config.resources_dir), bridge_(std::move(config)), executor_(bridge_, catalog_)
{
}

nlohmann::json McpServer::HandleInitialize(const nlohmann::json &)
{
    McpInitializeReplyDto reply;
    reply.protocolVersion = PRISM_MCP_PROTOCOL_VERSION;
    reply.serverInfo = {PRISM_MCP_SERVER_NAME, PRISM_MCP_SERVER_VERSION};
    reply.instructions = catalog_.LoadInstructions();
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandlePing(const nlohmann::json &)
{
    return nlohmann::json::object();
}

nlohmann::json McpServer::HandleToolsList(const nlohmann::json &)
{
    const McpToolsListReplyDto reply{catalog_.PublicTools()};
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

    McpToolResult outcome = executor_.Execute(name, arguments);
    McpToolCallReplyDto reply;
    reply.isError = !outcome.ok;
    reply.content.push_back(nlohmann::json(
        McpTextContentDto{PRISM_MCP_CONTENT_TYPE_TEXT, nlohmann::json(outcome).dump(2)}));
    if (outcome.ok && outcome.image_attachment && !outcome.image_attachment->data_base64.empty()) {
        reply.content.push_back(nlohmann::json(McpImageContentDto{
            PRISM_MCP_CONTENT_TYPE_IMAGE, std::move(outcome.image_attachment->data_base64),
            std::move(outcome.image_attachment->mime_type)}));
    }
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandleResourcesList(const nlohmann::json &)
{
    const McpResourcesListReplyDto reply{catalog_.PublicResources()};
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandleResourcesRead(const nlohmann::json &params)
{
    if (!params.is_object() || !params.contains(PRISM_MCP_RPC_KEY_URI) ||
        !params[PRISM_MCP_RPC_KEY_URI].is_string()) {
        throw std::invalid_argument("resources/read requires string 'uri'");
    }

    const std::string uri = params[PRISM_MCP_RPC_KEY_URI].get<std::string>();
    if (const auto *spec = catalog_.FindResourceByUri(uri); spec && !spec->file.empty()) {
        const auto text = catalog_.ReadRelativeFile(spec->file);
        if (!text) {
            throw std::invalid_argument("Resource file missing: " + spec->file);
        }

        const McpResourcesReadReplyDto reply{{{uri, spec->mimeType, *text}}};
        return nlohmann::json(reply);
    }

    const auto dynamic_type = ParseDynamicResource(uri);
    if (!dynamic_type) {
        throw std::invalid_argument("Unknown resource URI: " + uri);
    }

    McpToolResult outcome;
    switch (*dynamic_type) {
    case DynamicResourceType::DesktopState:
        outcome = executor_.Execute(McpToolType::GetOverview, nlohmann::json::object());
        break;
    case DynamicResourceType::ServicesCatalog:
        outcome = executor_.Execute(McpToolType::ListServices,
                                    nlohmann::json(McpListServicesArgsDto{true}));
        break;
    }

    const McpResourcesReadReplyDto reply{
        {{uri, PRISM_MCP_MIME_JSON, nlohmann::json(outcome).dump(2)}}};
    return nlohmann::json(reply);
}

nlohmann::json McpServer::HandlePromptsList(const nlohmann::json &)
{
    const McpPromptsListReplyDto reply{catalog_.PublicPrompts()};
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

    const auto rendered = catalog_.RenderPrompt(name, arguments);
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
        return MakeRpcError(id, kJsonRpcMethodNotFound, "Unknown MCP method: " + method_str);
    }

    using RpcHandler = nlohmann::json (McpServer::*)(const nlohmann::json &);

    struct RpcDispatchEntry {
        McpRpcMethod method;
        RpcHandler handler;
    };

    static constexpr std::array<RpcDispatchEntry, 8> kRpcMethods = {{
        {McpRpcMethod::Initialize, &McpServer::HandleInitialize},
        {McpRpcMethod::Ping, &McpServer::HandlePing},
        {McpRpcMethod::ToolsList, &McpServer::HandleToolsList},
        {McpRpcMethod::ToolsCall, &McpServer::HandleToolsCall},
        {McpRpcMethod::ResourcesList, &McpServer::HandleResourcesList},
        {McpRpcMethod::ResourcesRead, &McpServer::HandleResourcesRead},
        {McpRpcMethod::PromptsList, &McpServer::HandlePromptsList},
        {McpRpcMethod::PromptsGet, &McpServer::HandlePromptsGet},
    }};

    for (const auto &entry : kRpcMethods) {
        if (entry.method != *method) {
            continue;
        }

        try {
            return MakeRpcResult(id, (this->*entry.handler)(params));
        } catch (const std::invalid_argument &error) {
            return MakeRpcError(id, kJsonRpcInvalidParams, error.what());
        } catch (const std::exception &error) {
            return MakeRpcError(id, kJsonRpcInternalError, error.what());
        }
    }

    return MakeRpcError(id, kJsonRpcMethodNotFound, "Unknown MCP method: " + method_str);
}

int McpServer::RunStdio()
{
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string line;
    while (std::getline(std::cin, line)) {
        TrimTrailingCr(line);
        if (line.empty()) {
            continue;
        }

        const auto parsed = nlohmann::json::parse(line, nullptr, false);
        if (parsed.is_discarded()) {
            std::cout
                << MakeRpcError(nullptr, kJsonRpcParseError, "Malformed JSON-RPC input").dump()
                << '\n'
                << std::flush;
            continue;
        }

        const auto response = HandleMessage(parsed);
        if (response) {
            std::cout << response->dump() << '\n' << std::flush;
        }
    }

    return 0;
}

} // namespace prism::mcp
