#pragma once
#include "prism/runtime/theme_domain_handler.hpp"
#include <filesystem>
#include <string_view>

namespace prism::theme {
// Compile theme.prism#Default from a complete module document in memory.
// Explicit native imports only; use PrepareFrontend with an index for other sources.
runtime::ThemeDefinition PrepareTheme(std::string_view source, runtime::CatalogLease catalog = {},
                                      compiler::SourceOrigin origin = {});
// Resolve a complete theme DSL into a backend-independent immutable value.
contracts::ThemeSnapshot CompileTheme(std::string_view source, std::uint64_t generation = 0,
                                      std::string_view color_scheme = "dark",
                                      const contracts::MotionSet *motion = nullptr);
// Packages export theme.prism#Default; imported files stay below the package root.
contracts::ThemeSnapshot LoadTheme(const std::filesystem::path &root, std::string_view id,
                                   std::uint64_t generation = 0,
                                   std::string_view color_scheme = "dark");
std::filesystem::path DefaultThemeRoot();
} // namespace prism::theme
