#pragma once
#include "prism/runtime/theme_domain_handler.hpp"
#include <filesystem>
#include <string_view>

namespace prism::theme {
// Prepare pure, owning theme data without resolving MotionSet resources.
runtime::ThemeDefinition PrepareTheme(std::string_view source, runtime::CatalogLease catalog = {},
                                      compiler::SourceOrigin origin = {});
// Resolve a complete theme DSL into a backend-independent immutable value.
contracts::ThemeSnapshot CompileTheme(std::string_view source, std::uint64_t generation = 0,
                                      std::string_view color_scheme = "dark",
                                      const contracts::MotionSet *motion = nullptr);
// Packages contain one theme.prism. The ID and resources stay below root.
contracts::ThemeSnapshot LoadTheme(const std::filesystem::path &root, std::string_view id,
                                   std::uint64_t generation = 0,
                                   std::string_view color_scheme = "dark");
std::filesystem::path DefaultThemeRoot();
} // namespace prism::theme
