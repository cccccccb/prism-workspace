#pragma once

#include "gateway_types.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::mcp {

struct LoadedProviderPackage {
    std::filesystem::path base_dir;
    ProviderManifestDto manifest;
    ProviderTransportKind transport{ProviderTransportKind::Uds};
};

struct RegisteredResource {
    std::filesystem::path base_dir;
    ResourceSpecDto spec;
};

struct RegisteredPrompt {
    std::filesystem::path base_dir;
    PromptSpecDto spec;
};

struct RegisteredTool {
    std::string provider_id; // Empty for gateway built-in tools
    ToolSpecDto spec;
};

class GatewayManifest {
public:
    GatewayManifest(const std::filesystem::path &explicit_resources_dir,
                    const std::filesystem::path &explicit_providers_dir);

    const std::filesystem::path &ResourcesDir() const noexcept
    {
        return resources_dir_;
    }

    const std::filesystem::path &ProvidersDir() const noexcept
    {
        return providers_dir_;
    }

    const std::vector<LoadedProviderPackage> &Providers() const noexcept
    {
        return providers_;
    }

    std::string LoadInstructions() const;
    std::vector<McpPublicResourceDto> PublicResources() const;
    std::vector<McpPublicPromptDto> PublicPrompts() const;
    std::vector<McpPublicToolDto> PublicTools() const;

    const RegisteredResource *FindResourceByUri(std::string_view uri) const noexcept;
    const RegisteredResource *FindGuideByTopic(std::string_view topic) const noexcept;
    const RegisteredTool *FindTool(std::string_view name) const noexcept;
    const RegisteredPrompt *FindPrompt(std::string_view name) const noexcept;
    const ErrorTemplateDto *FindErrorTemplate(std::string_view code) const noexcept;

    std::optional<std::string> ReadConfinedFile(const std::filesystem::path &base_dir,
                                                std::string_view relative_path) const;
    std::optional<McpPromptReplyDto> RenderPrompt(std::string_view name,
                                                  const nlohmann::json &arguments) const;

    static std::string RenderTemplate(std::string_view tmpl, const TemplateVars &vars);

private:
    static std::filesystem::path ResolveResourcesDir(const std::filesystem::path &explicit_dir);
    static std::filesystem::path ResolveProvidersDir(const std::filesystem::path &resources_dir,
                                                     const std::filesystem::path &explicit_dir);
    void LoadGatewayFile();
    void DiscoverProviders();
    void RefreshDynamicGuideTopics();

    std::filesystem::path resources_dir_;
    std::filesystem::path providers_dir_;
    std::string instructions_file_;
    std::vector<LoadedProviderPackage> providers_;
    std::vector<RegisteredResource> resources_;
    std::vector<RegisteredPrompt> prompts_;
    std::vector<RegisteredTool> tools_;
    std::map<std::string, ErrorTemplateDto> errors_;
};

} // namespace prism::mcp
