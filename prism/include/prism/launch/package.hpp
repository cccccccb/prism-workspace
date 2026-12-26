#pragma once
#include "prism/contracts/launch.hpp"
#include "prism/contracts/layer_surface.hpp"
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
    std::optional<std::string> decoration_entry;
    std::optional<std::string> decoration_ir_cache;
};

struct LayerManifestSpec {
    std::string namespace_name;
    contracts::LayerPlane plane{contracts::LayerPlane::Top};
    std::uint8_t anchor{};
    std::optional<std::int32_t> exclusive_zone;
    std::string exclusive_edge;
    std::uint32_t width{};
    std::uint32_t height{};
    std::string width_token;
    std::string height_token;
    std::string bleed_token;
    std::int32_t margin_top{};
    std::int32_t margin_right{};
    std::int32_t margin_bottom{};
    std::int32_t margin_left{};
    contracts::LayerKeyboardMode keyboard_mode{contracts::LayerKeyboardMode::None};
};

struct AppManifest {
    std::string app_id;
    std::string name;
    std::string version;
    bool hidden{false};
    PackageFrontend master;
    std::optional<PackageFrontend> preview;
    std::optional<LumenUiPackage> lumen_ui;
    std::optional<LayerManifestSpec> layer;
    std::string module;
    std::string assets;
    std::vector<std::string> capabilities;
    int width{640};
    int height{400};
};

contracts::LayerSurfaceConfig
ResolveLayerSurfaceConfig(const LayerManifestSpec &spec,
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
