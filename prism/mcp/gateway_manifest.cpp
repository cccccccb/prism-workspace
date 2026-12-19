#include "gateway_manifest.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <utility>

namespace prism::mcp {

namespace {

std::optional<std::string> ReadTextFile(const std::filesystem::path &path)
{
    std::ifstream in(path);
    if (!in) {
        return std::nullopt;
    }

    std::ostringstream buf;
    buf << in.rdbuf();
    return buf.str();
}

bool HasGatewayFile(const std::filesystem::path &dir)
{
    std::error_code ec;
    return !dir.empty() && std::filesystem::is_regular_file(dir / PRISM_MCP_GATEWAY_FILENAME, ec);
}

std::string ExtractPromptArg(const nlohmann::json &args, const PromptArgSpecDto &spec)
{
    if (args.is_object() && args.contains(spec.name) && args.at(spec.name).is_string()) {
        return args.at(spec.name).get<std::string>();
    }

    return spec.default_value;
}

} // namespace

std::filesystem::path
GatewayManifest::ResolveResourcesDir(const std::filesystem::path &explicit_dir)
{
    if (HasGatewayFile(explicit_dir)) {
        return explicit_dir;
    }

    if (const char *env_dir = std::getenv(PRISM_MCP_ENV_RESOURCES_DIR);
        env_dir && env_dir[0] != '\0') {
        const std::filesystem::path env_path(env_dir);
        if (HasGatewayFile(env_path)) {
            return env_path;
        }
    }

    std::error_code ec;
    const auto exe = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec) {
        const auto installed = exe.parent_path().parent_path() / "share" / "prism" / "mcp";
        if (HasGatewayFile(installed)) {
            return installed;
        }
    }

    const std::filesystem::path cwd_fallback =
        std::filesystem::current_path(ec) / "resources" / "mcp";
    if (!ec && HasGatewayFile(cwd_fallback)) {
        return cwd_fallback;
    }

    return explicit_dir;
}

std::filesystem::path
GatewayManifest::ResolveProvidersDir(const std::filesystem::path &resources_dir,
                                     const std::filesystem::path &explicit_dir)
{
    std::error_code ec;
    if (!explicit_dir.empty() && std::filesystem::is_directory(explicit_dir, ec)) {
        return explicit_dir;
    }

    if (const char *env_dir = std::getenv(PRISM_MCP_ENV_PROVIDERS_DIR);
        env_dir && env_dir[0] != '\0') {
        const std::filesystem::path env_path(env_dir);
        if (std::filesystem::is_directory(env_path, ec)) {
            return env_path;
        }
    }

    const auto nested = resources_dir / PRISM_MCP_PROVIDERS_SUBDIR;
    if (!resources_dir.empty() && std::filesystem::is_directory(nested, ec)) {
        return nested;
    }

    const auto exe = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec) {
        const auto installed = exe.parent_path().parent_path() / "share" / "prism" / "mcp" /
                               PRISM_MCP_PROVIDERS_SUBDIR;
        if (std::filesystem::is_directory(installed, ec)) {
            return installed;
        }
    }

    return nested;
}

GatewayManifest::GatewayManifest(const std::filesystem::path &explicit_resources_dir,
                                 const std::filesystem::path &explicit_providers_dir)
    : resources_dir_(ResolveResourcesDir(explicit_resources_dir)),
      providers_dir_(ResolveProvidersDir(resources_dir_, explicit_providers_dir))
{
    LoadGatewayFile();
    DiscoverProviders();
    RefreshDynamicGuideTopics();
}

void GatewayManifest::LoadGatewayFile()
{
    const auto raw = ReadTextFile(resources_dir_ / PRISM_MCP_GATEWAY_FILENAME);
    if (!raw) {
        return;
    }

    const auto parsed = nlohmann::json::parse(*raw, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return;
    }

    GatewayManifestDto dto;
    try {
        dto = parsed.get<GatewayManifestDto>();
    } catch (const std::exception &error) {
        std::cerr << PRISM_MCP_SERVER_NAME << ": invalid gateway manifest: " << error.what()
                  << '\n';
        return;
    }

    instructions_file_ = std::move(dto.instructions_file);
    for (auto &res : dto.resources) {
        resources_.push_back({resources_dir_, std::move(res)});
    }
    for (auto &prompt : dto.prompts) {
        prompts_.push_back({resources_dir_, std::move(prompt)});
    }
    for (auto &tool : dto.tools) {
        tools_.push_back({{}, std::move(tool)});
    }
    for (auto &[code, tmpl] : dto.errors) {
        errors_[code] = std::move(tmpl);
    }
}

void GatewayManifest::DiscoverProviders()
{
    std::error_code ec;
    if (!std::filesystem::is_directory(providers_dir_, ec)) {
        return;
    }

    std::vector<std::filesystem::path> dirs;
    for (const auto &entry : std::filesystem::directory_iterator(providers_dir_, ec)) {
        if (ec) {
            break;
        }
        if (entry.is_directory(ec)) {
            dirs.push_back(entry.path());
        }
    }
    std::sort(dirs.begin(), dirs.end());

    std::set<std::string> seen_provider_ids;
    std::set<std::string> seen_tool_names;
    for (const auto &existing : tools_) {
        seen_tool_names.insert(existing.spec.name);
    }

    for (const auto &dir : dirs) {
        const auto manifest_path = dir / PRISM_MCP_PROVIDER_MANIFEST_FILENAME;
        const auto raw = ReadTextFile(manifest_path);
        if (!raw) {
            continue;
        }

        const auto parsed = nlohmann::json::parse(*raw, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object()) {
            std::cerr << PRISM_MCP_SERVER_NAME << ": skipping invalid JSON provider manifest '"
                      << manifest_path.string() << "'\n";
            continue;
        }

        ProviderManifestDto dto;
        try {
            dto = parsed.get<ProviderManifestDto>();
        } catch (const std::exception &error) {
            std::cerr << PRISM_MCP_SERVER_NAME << ": malformed provider manifest '"
                      << manifest_path.string() << "': " << error.what() << '\n';
            continue;
        }

        if (!dto.enabled || dto.id.empty()) {
            continue;
        }

        const auto transport = ParseTransportKind(dto.transport);
        if (!transport) {
            std::cerr << PRISM_MCP_SERVER_NAME << ": unsupported transport '" << dto.transport
                      << "' in provider '" << dto.id << "'\n";
            continue;
        }

        if (!seen_provider_ids.insert(dto.id).second) {
            std::cerr << PRISM_MCP_SERVER_NAME << ": duplicate provider id '" << dto.id << "'\n";
            continue;
        }

        for (auto &res : dto.resources) {
            resources_.push_back({dir, std::move(res)});
        }
        for (auto &prompt : dto.prompts) {
            prompts_.push_back({dir, std::move(prompt)});
        }
        for (auto &tool : dto.tools) {
            if (!tool.name.empty() && seen_tool_names.insert(tool.name).second) {
                tools_.push_back({dto.id, std::move(tool)});
            }
        }
        for (auto &[code, tmpl] : dto.errors) {
            errors_[code] = std::move(tmpl);
        }

        providers_.push_back({dir, std::move(dto), *transport});
    }
}

void GatewayManifest::RefreshDynamicGuideTopics()
{
    nlohmann::json topics = nlohmann::json::array();
    for (const auto &res : resources_) {
        if (!res.spec.topic.empty()) {
            topics.push_back(res.spec.topic);
        }
    }

    if (topics.empty()) {
        return;
    }

    for (auto &tool : tools_) {
        if (tool.spec.name == PRISM_MCP_BUILTIN_READ_GUIDE && tool.spec.inputSchema.is_object() &&
            tool.spec.inputSchema.contains("properties") &&
            tool.spec.inputSchema["properties"].contains("topic")) {
            tool.spec.inputSchema["properties"]["topic"]["enum"] = topics;
            break;
        }
    }
}

std::string GatewayManifest::LoadInstructions() const
{
    if (instructions_file_.empty()) {
        return {};
    }

    return ReadConfinedFile(resources_dir_, instructions_file_).value_or(std::string{});
}

std::vector<McpPublicResourceDto> GatewayManifest::PublicResources() const
{
    std::vector<McpPublicResourceDto> out;
    out.reserve(resources_.size());
    for (const auto &res : resources_) {
        out.push_back({res.spec.uri, res.spec.name, res.spec.description, res.spec.mimeType});
    }

    return out;
}

std::vector<McpPublicPromptDto> GatewayManifest::PublicPrompts() const
{
    std::vector<McpPublicPromptDto> out;
    out.reserve(prompts_.size());
    for (const auto &prompt : prompts_) {
        McpPublicPromptDto pub{prompt.spec.name, prompt.spec.description, {}};
        for (const auto &arg : prompt.spec.arguments) {
            pub.arguments.push_back({arg.name, arg.description, arg.required});
        }
        out.push_back(std::move(pub));
    }

    return out;
}

std::vector<McpPublicToolDto> GatewayManifest::PublicTools() const
{
    std::vector<McpPublicToolDto> out;
    out.reserve(tools_.size());
    for (const auto &tool : tools_) {
        out.push_back({tool.spec.name, tool.spec.description, tool.spec.inputSchema});
    }

    return out;
}

const RegisteredResource *GatewayManifest::FindResourceByUri(std::string_view uri) const noexcept
{
    for (const auto &res : resources_) {
        if (res.spec.uri == uri) {
            return &res;
        }
    }

    return nullptr;
}

const RegisteredResource *GatewayManifest::FindGuideByTopic(std::string_view topic) const noexcept
{
    for (const auto &res : resources_) {
        if (!res.spec.topic.empty() && res.spec.topic == topic) {
            return &res;
        }
    }

    return nullptr;
}

const RegisteredTool *GatewayManifest::FindTool(std::string_view name) const noexcept
{
    for (const auto &tool : tools_) {
        if (tool.spec.name == name) {
            return &tool;
        }
    }

    return nullptr;
}

const RegisteredPrompt *GatewayManifest::FindPrompt(std::string_view name) const noexcept
{
    for (const auto &prompt : prompts_) {
        if (prompt.spec.name == name) {
            return &prompt;
        }
    }

    return nullptr;
}

const ErrorTemplateDto *GatewayManifest::FindErrorTemplate(std::string_view code) const noexcept
{
    const auto it = errors_.find(std::string(code));
    if (it == errors_.end()) {
        return nullptr;
    }

    return &it->second;
}

std::optional<std::string> GatewayManifest::ReadConfinedFile(const std::filesystem::path &base_dir,
                                                             std::string_view relative_path) const
{
    if (base_dir.empty() || relative_path.empty()) {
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

    return ReadTextFile(base_dir / rel);
}

std::optional<McpPromptReplyDto>
GatewayManifest::RenderPrompt(std::string_view name, const nlohmann::json &arguments) const
{
    const auto *entry = FindPrompt(name);
    if (!entry) {
        return std::nullopt;
    }

    const auto raw = ReadConfinedFile(entry->base_dir, entry->spec.file);
    if (!raw) {
        return std::nullopt;
    }

    TemplateVars vars;
    for (const auto &arg : entry->spec.arguments) {
        vars.emplace(arg.name, ExtractPromptArg(arguments, arg));
    }

    McpPromptReplyDto reply;
    reply.description = entry->spec.description;
    reply.messages.push_back(
        McpPromptMessageDto{PRISM_MCP_ROLE_USER, McpTextContentDto{PRISM_MCP_CONTENT_TYPE_TEXT,
                                                                   RenderTemplate(*raw, vars)}});
    return reply;
}

std::string GatewayManifest::RenderTemplate(std::string_view tmpl, const TemplateVars &vars)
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

} // namespace prism::mcp
