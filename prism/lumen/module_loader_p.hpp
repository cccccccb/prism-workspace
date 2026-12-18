#pragma once

#include "prism/ir/compiled_package_ir.hpp"
#include "prism/lumen/ast.hpp"
#include "prism/lumen/compiler.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism::lumen {

struct LoadedModule {
    std::uint32_t id{0};
    std::filesystem::path canonical_path;
    std::string uri;
    std::string source_text;
    ModuleAst ast;
    std::unordered_map<std::string, std::uint32_t> import_targets;
};

struct ModuleDag {
    std::filesystem::path package_root;
    std::vector<LoadedModule> modules; // Topological order: dependencies before dependents
    std::uint32_t entry_module{0};
    ir::Sha256Digest content_digest{};
};

class ModuleLoader {
public:
    explicit ModuleLoader(const CompileOptions &options);

    ModuleDag LoadFromFile(const std::filesystem::path &entry_path);
    ModuleDag LoadFromMemory(std::string_view source, std::string_view uri);

private:
    std::filesystem::path ResolveImportPath(const std::filesystem::path &from_file,
                                            const std::string &import_target,
                                            const compiler::SourceOrigin &origin,
                                            compiler::SourceSpan span) const;
    std::uint32_t VisitFile(const std::filesystem::path &path,
                            std::vector<std::filesystem::path> &stack,
                            std::unordered_map<std::string, std::uint32_t> &visited,
                            std::vector<LoadedModule> &ordered);

    const CompileOptions &options_;
    std::filesystem::path root_;
};

} // namespace prism::lumen
