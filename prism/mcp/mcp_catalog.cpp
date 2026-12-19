#include "mcp_protocol.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>

namespace prism::mcp {

namespace {

static std::optional<std::string> ReadTextFile(const std::filesystem::path &path)
{
    std::ifstream in(path);
    if (!in) {
        return std::nullopt;
    }

    std::ostringstream buf;
    buf << in.rdbuf();
    return buf.str();
}

static bool HasCatalogFile(const std::filesystem::path &dir)
{
    std::error_code ec;
    return !dir.empty() && std::filesystem::is_regular_file(dir / PRISM_MCP_CATALOG_FILENAME, ec);
}

static std::string ExtractPromptArg(const nlohmann::json &args, const PromptArgSpecDto &spec)
{
    if (args.is_object() && args.contains(spec.name) && args.at(spec.name).is_string()) {
        return args.at(spec.name).get<std::string>();
    }

    return spec.default_value;
}

} // namespace

std::filesystem::path McpCatalog::ResolveResourcesDir(const std::filesystem::path &explicit_dir)
{
    if (HasCatalogFile(explicit_dir)) {
        return explicit_dir;
    }

    if (const char *env_dir = std::getenv(PRISM_MCP_ENV_RESOURCES_DIR);
        env_dir && env_dir[0] != '\0') {
        const std::filesystem::path env_path(env_dir);
        if (HasCatalogFile(env_path)) {
            return env_path;
        }
    }

    std::error_code ec;
    const auto exe = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec) {
        const auto installed = exe.parent_path().parent_path() / "share" / "prism" / "mcp";
        if (HasCatalogFile(installed)) {
            return installed;
        }
    }

    const std::filesystem::path cwd_fallback =
        std::filesystem::current_path(ec) / "resources" / "mcp";
    if (!ec && HasCatalogFile(cwd_fallback)) {
        return cwd_fallback;
    }

    return explicit_dir;
}

McpCatalog::McpCatalog(const std::filesystem::path &explicit_dir)
    : root_dir_(ResolveResourcesDir(explicit_dir))
{
    const auto raw = ReadTextFile(root_dir_ / PRISM_MCP_CATALOG_FILENAME);
    if (!raw) {
        return;
    }

    const auto parsed = nlohmann::json::parse(*raw, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return;
    }

    catalog_ = parsed.get<McpCatalogDto>();
    loaded_ = true;
}

std::string McpCatalog::LoadInstructions() const
{
    if (catalog_.instructions_file.empty()) {
        return {};
    }

    return ReadRelativeFile(catalog_.instructions_file).value_or(std::string{});
}

std::vector<McpPublicResourceDto> McpCatalog::PublicResources() const
{
    std::vector<McpPublicResourceDto> out;
    out.reserve(catalog_.resources.size());
    for (const auto &res : catalog_.resources) {
        out.push_back({res.uri, res.name, res.description, res.mimeType});
    }

    return out;
}

std::vector<McpPublicPromptDto> McpCatalog::PublicPrompts() const
{
    std::vector<McpPublicPromptDto> out;
    out.reserve(catalog_.prompts.size());
    for (const auto &prompt : catalog_.prompts) {
        McpPublicPromptDto pub{prompt.name, prompt.description, {}};
        for (const auto &arg : prompt.arguments) {
            pub.arguments.push_back({arg.name, arg.description, arg.required});
        }
        out.push_back(std::move(pub));
    }

    return out;
}

std::vector<McpPublicToolDto> McpCatalog::PublicTools() const
{
    std::vector<McpPublicToolDto> out;
    out.reserve(catalog_.tools.size());
    for (const auto &tool : catalog_.tools) {
        out.push_back({tool.name, tool.description, tool.inputSchema});
    }

    return out;
}

const ResourceSpecDto *McpCatalog::FindResourceByUri(std::string_view uri) const noexcept
{
    for (const auto &res : catalog_.resources) {
        if (res.uri == uri) {
            return &res;
        }
    }

    return nullptr;
}

const ResourceSpecDto *McpCatalog::FindGuideByTopic(std::string_view topic) const noexcept
{
    for (const auto &res : catalog_.resources) {
        if (!res.topic.empty() && res.topic == topic) {
            return &res;
        }
    }

    return nullptr;
}

const ToolSpecDto *McpCatalog::FindTool(std::string_view name) const noexcept
{
    for (const auto &tool : catalog_.tools) {
        if (tool.name == name) {
            return &tool;
        }
    }

    return nullptr;
}

const PromptSpecDto *McpCatalog::FindPrompt(std::string_view name) const noexcept
{
    for (const auto &prompt : catalog_.prompts) {
        if (prompt.name == name) {
            return &prompt;
        }
    }

    return nullptr;
}

const ErrorTemplateDto *McpCatalog::FindErrorTemplate(std::string_view code) const noexcept
{
    const auto it = catalog_.errors.find(std::string(code));
    if (it == catalog_.errors.end()) {
        return nullptr;
    }

    return &it->second;
}

std::optional<std::string> McpCatalog::ReadRelativeFile(std::string_view relative_path) const
{
    if (root_dir_.empty() || relative_path.empty()) {
        return std::nullopt;
    }

    const std::filesystem::path rel(relative_path);
    if (rel.is_absolute()) {
        return std::nullopt;
    }

    for (const auto &part : rel) {
        if (part == PRISM_MCP_PATH_PARENT_DIR) {
            return std::nullopt;
        }
    }

    return ReadTextFile(root_dir_ / rel);
}

std::optional<McpPromptReplyDto> McpCatalog::RenderPrompt(std::string_view name,
                                                          const nlohmann::json &arguments) const
{
    const auto *spec = FindPrompt(name);
    if (!spec) {
        return std::nullopt;
    }

    const auto raw = ReadRelativeFile(spec->file);
    if (!raw) {
        return std::nullopt;
    }

    TemplateVars vars;
    for (const auto &arg : spec->arguments) {
        vars.emplace(arg.name, ExtractPromptArg(arguments, arg));
    }

    McpPromptReplyDto reply;
    reply.description = spec->description;
    reply.messages.push_back(
        McpPromptMessageDto{PRISM_MCP_ROLE_USER, McpTextContentDto{PRISM_MCP_CONTENT_TYPE_TEXT,
                                                                   RenderTemplate(*raw, vars)}});
    return reply;
}

std::string McpCatalog::RenderTemplate(std::string_view tmpl, const TemplateVars &vars)
{
    constexpr std::string_view kOpen = PRISM_MCP_TEMPLATE_OPEN;
    constexpr std::string_view kClose = PRISM_MCP_TEMPLATE_CLOSE;

    std::string out;
    out.reserve(tmpl.size() + 32U);

    std::size_t pos = 0;
    while (pos < tmpl.size()) {
        const std::size_t open = tmpl.find(kOpen, pos);
        if (open == std::string_view::npos) {
            out.append(tmpl.substr(pos));
            break;
        }

        out.append(tmpl.substr(pos, open - pos));
        const std::size_t close = tmpl.find(kClose, open + kOpen.size());
        if (close == std::string_view::npos) {
            out.append(tmpl.substr(open));
            break;
        }

        const std::string key(tmpl.substr(open + kOpen.size(), close - (open + kOpen.size())));
        if (const auto it = vars.find(key); it != vars.end()) {
            out.append(it->second);
        }
        pos = close + kClose.size();
    }

    return out;
}

McpErrorBuilder::McpErrorBuilder(const McpCatalog &catalog, std::string agent_app_id)
    : catalog_(catalog), agent_app_id_(std::move(agent_app_id))
{
}

McpToolResult McpErrorBuilder::Build(McpToolType tool, McpErrorCode code, std::string detail,
                                     TemplateVars extra_vars) const
{
    return Build(ToolTypeName(tool), code, std::move(detail), std::move(extra_vars));
}

McpToolResult McpErrorBuilder::Build(std::string_view action, McpErrorCode code, std::string detail,
                                     TemplateVars extra_vars) const
{
    const std::string code_str(ErrorCodeName(code));
    extra_vars.emplace(PRISM_MCP_VAR_DETAIL, std::move(detail));
    extra_vars.emplace(PRISM_MCP_VAR_AGENT_APP_ID, agent_app_id_);

    McpErrorDetailDto err;
    err.code = code_str;

    if (const auto *tmpl = catalog_.FindErrorTemplate(code_str)) {
        err.message = McpCatalog::RenderTemplate(tmpl->message_template, extra_vars);
        err.fix_hint = McpCatalog::RenderTemplate(tmpl->fix_hint_template, extra_vars);
        err.recoverable = tmpl->recoverable;
    } else {
        err.message = extra_vars[PRISM_MCP_VAR_DETAIL];
        err.recoverable = true;
    }

    McpToolResult res;
    res.ok = false;
    res.action = std::string(action);
    res.summary = err.message;
    res.verified = false;
    res.error = std::move(err);
    return res;
}

McpToolResult McpErrorBuilder::BuildFromService(McpToolType tool, svc::Status status,
                                                std::string detail, TemplateVars extra_vars) const
{
    return Build(tool, ErrorCodeFromServiceStatus(status), std::move(detail),
                 std::move(extra_vars));
}

McpResponseFormatter::McpResponseFormatter(const McpCatalog &catalog) : catalog_(catalog)
{
}

McpToolResult McpResponseFormatter::Ok(McpToolType tool, nlohmann::json payload, bool verified,
                                       const TemplateVars &vars) const
{
    const std::string_view action = ToolTypeName(tool);

    McpToolResult res;
    res.ok = true;
    res.action = std::string(action);
    res.verified = verified;
    res.result = std::move(payload);

    if (const auto *spec = catalog_.FindTool(action)) {
        res.summary = McpCatalog::RenderTemplate(spec->summary_template, vars);
        res.next_suggested_tools.reserve(spec->next_suggested_tools.size());
        for (const auto &step : spec->next_suggested_tools) {
            res.next_suggested_tools.push_back(McpCatalog::RenderTemplate(step, vars));
        }
    }

    return res;
}

} // namespace prism::mcp
