#pragma once
#include "prism/runtime/theme_domain_handler.hpp"
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::theme {
struct ThemeDescriptor {
    std::string id;
    std::string name;
    std::optional<std::string> extends_id;
    std::string motion_id;
    std::string icon_theme;
    std::vector<runtime::ThemePaletteMeta> palettes;
    std::filesystem::path source_root;
};

// Compile theme.prism#Default from a complete standalone module document in memory.
// Explicit native imports only; use PrepareFrontend with an index for other sources.
runtime::ThemeDefinition PrepareTheme(std::string_view source, runtime::CatalogLease catalog = {},
                                      compiler::SourceOrigin origin = {});
// Resolve a complete standalone theme DSL into a backend-independent immutable value.
contracts::ThemeSnapshot CompileTheme(std::string_view source, std::uint64_t generation = 0,
                                      std::string_view color_scheme = "dark",
                                      const contracts::MotionSet *motion = nullptr);
// Packages export theme.prism#Default; imported files stay below the package root.
// Supports theme inheritance (extends) within the given root.
contracts::ThemeSnapshot LoadTheme(const std::filesystem::path &root, std::string_view id,
                                   std::uint64_t generation = 0,
                                   std::string_view color_scheme = "dark");
// Search multiple roots in priority order (e.g. XDG user dir > system dir) for both target and
// inherited parent themes.
contracts::ThemeSnapshot LoadThemeFromRoots(std::span<const std::filesystem::path> roots,
                                            std::string_view id, std::uint64_t generation = 0,
                                            std::string_view color_scheme = "dark");
// Enumerate valid themes visible across search roots (higher-priority roots override lower ones).
std::vector<ThemeDescriptor> ListThemes(std::span<const std::filesystem::path> roots);
// Returns XDG user themes dir (if present) followed by primary_root (or DefaultThemeRoot()).
std::vector<std::filesystem::path>
DefaultThemeSearchRoots(const std::filesystem::path &primary_root = {});
std::filesystem::path DefaultThemeRoot();
} // namespace prism::theme
