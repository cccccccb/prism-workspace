#pragma once
#include "prism/runtime/motion_domain_handler.hpp"
#include <filesystem>
#include <string_view>

namespace prism::theme {
// Compile motion.prism#Default from a complete module document in memory.
// Use PrepareFrontend with an index for imports from other source files.
runtime::MotionDefinition PrepareMotion(std::string_view source, runtime::CatalogLease catalog = {},
                                        compiler::SourceOrigin origin = {});
contracts::MotionSet CompileMotion(std::string_view source);
contracts::MotionSet LoadMotion(const std::filesystem::path &root, std::string_view id);
} // namespace prism::theme
