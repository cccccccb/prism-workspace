#pragma once
#include "prism/contracts/launch.hpp"
#include "prism/contracts/shell_surface.hpp"
#include "prism/contracts/theme.hpp"
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::launch {
enum class PackageSourceKind { Directory, Pack };
enum class PackageFrontendKind { View, Loading };
enum class AppTrustDomain : std::uint8_t { UserPackage = 0, SystemPackage = 1 };

struct SandboxPolicy {
    bool allow_network{false};

    constexpr bool operator==(const SandboxPolicy &) const noexcept = default;
};

struct PackageSource {
    std::string id;
    PackageSourceKind kind{PackageSourceKind::Directory};
    std::string path;
};

struct PackageModule {
    std::string provider, manifest;
};

struct PackageResource {
    std::string authority, source;
};

struct PackageFrontend {
    std::string application, provider, root, entry;
    PackageFrontendKind kind{PackageFrontendKind::View};
    std::vector<std::string> dependencies;
    std::vector<PackageSource> sources;
    std::vector<PackageModule> modules;
    std::vector<PackageResource> resources;
};

struct LumenUiPackage {
    std::string entry;
    std::optional<std::string> preview;
    std::optional<std::string> ir_cache;
};

struct ShellManifestSpec {
    std::string slot;
    contracts::SurfaceLayer layer{contracts::SurfaceLayer::Chrome};
    std::uint8_t anchor{};
    contracts::ShellExclusiveEdge exclusive_edge{contracts::ShellExclusiveEdge::None};
    std::uint16_t width{};
    std::uint16_t height{};
    std::uint16_t exclusive_thickness{};
    std::string width_token;
    std::string height_token;
    std::string bleed_token;
    std::uint32_t policies{};
};

struct AppManifest {
    std::string app_id;
    std::string name;
    std::string version;
    PackageFrontend master;
    std::optional<PackageFrontend> preview;
    std::optional<LumenUiPackage> lumen_ui;
    std::optional<ShellManifestSpec> shell;
    std::string module;
    std::string assets;
    std::vector<std::string> capabilities;
    int width{640};
    int height{400};
};

contracts::ShellSurfaceSpec ResolveShellSurfaceSpec(const ShellManifestSpec &spec,
                                                    const contracts::ThemeSnapshot &theme) noexcept;

struct AppPackage {
    AppManifest manifest;
    std::filesystem::path root, module, assets;
};

bool ValidAppId(std::string_view id);
// Strict schema v1: unknown/duplicate fields, incompatible ABI, invalid paths
// and wrong types fail. No shell role or arbitrary exec command is accepted.
AppManifest ParseManifest(std::string_view json);
// Resolves business/assets beneath root. Frontend sources resolve on budgeted workers.
// Package files must remain immutable for the lifetime of a launched instance.
AppPackage LoadRegisteredPackage(const std::filesystem::path &apps_root, std::string_view app_id);
AppPackage LoadPackage(const std::filesystem::path &root);
} // namespace prism::launch
