#pragma once
#include "prism/contracts/launch.hpp"
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::launch {
enum class PackageSourceKind { Directory, Pack };
enum class PackageFrontendKind { View, Loading };
enum class SandboxProfile : std::uint8_t { App = 0, System = 1 };

std::string_view SandboxProfileName(SandboxProfile profile) noexcept;
std::optional<SandboxProfile> ParseSandboxProfile(std::string_view name) noexcept;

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

struct AppManifest {
    std::string app_id;
    std::string name;
    std::string version;
    PackageFrontend master;
    std::optional<PackageFrontend> preview;
    std::optional<LumenUiPackage> lumen_ui;
    std::string module;
    std::string assets;
    std::vector<std::string> capabilities;
    SandboxProfile sandbox{SandboxProfile::App};
    int width{640};
    int height{400};
};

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
