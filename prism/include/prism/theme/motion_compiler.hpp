#pragma once
#include "prism/runtime/motion_domain_handler.hpp"
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::theme {

struct MotionDescriptor {
    std::string id;
    std::optional<std::string> extends_id;
    bool reduced_motion{false};
    std::vector<std::string> transitions;
    std::vector<std::string> choreographies;
    std::filesystem::path source_root;
};

// Compile motion.prism#Default from a complete module document in memory.
// Use PrepareFrontend with an index for imports from other source files.
runtime::MotionDefinition PrepareMotion(std::string_view source, runtime::CatalogLease catalog = {},
                                        compiler::SourceOrigin origin = {});
contracts::MotionSet CompileMotion(std::string_view source);
contracts::MotionSet LoadMotion(const std::filesystem::path &root, std::string_view id);
contracts::MotionSet LoadMotionFromRoots(std::span<const std::filesystem::path> roots,
                                         std::string_view id);
std::vector<MotionDescriptor> ListMotions(std::span<const std::filesystem::path> roots);
std::vector<std::filesystem::path>
DefaultMotionSearchRoots(const std::filesystem::path &primary_root = {});
std::filesystem::path SiblingMotionsRoot(const std::filesystem::path &themes_root);
std::filesystem::path DefaultMotionRoot();

} // namespace prism::theme
