#include "module_loader_p.hpp"

#include "lexer_p.hpp"
#include "parser_p.hpp"
#include "sha256_p.hpp"

#include "prism/compiler/error.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace prism::lumen {

namespace {

static std::string ReadWholeFile(const std::filesystem::path &path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw compiler::CompilerError(0, "Failed to open DSL source file: " + path.string());
    }

    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

static bool IsWithinRoot(const std::filesystem::path &root, const std::filesystem::path &candidate)
{
    auto root_it = root.begin();
    auto cand_it = candidate.begin();
    for (; root_it != root.end() && cand_it != candidate.end(); ++root_it, ++cand_it) {
        if (*root_it != *cand_it) {
            return false;
        }
    }
    return root_it == root.end();
}

static ModuleAst ParseSourceText(std::string_view source, const compiler::SourceOrigin &origin)
{
    LumenLexer lexer(source, origin);
    auto tokens = lexer.Tokenize();
    LumenParser parser(std::move(tokens), origin);
    return parser.ParseModule();
}

} // namespace

ModuleLoader::ModuleLoader(const CompileOptions &options) : options_(options)
{
}

ModuleDag ModuleLoader::LoadFromFile(const std::filesystem::path &entry_path)
{
    if (!std::filesystem::exists(entry_path)) {
        throw compiler::CompilerError(0, "Entry file does not exist: " + entry_path.string());
    }

    const auto canonical_entry = std::filesystem::weakly_canonical(entry_path);
    root_ = options_.package_root.empty()
                ? canonical_entry.parent_path()
                : std::filesystem::weakly_canonical(options_.package_root);

    std::vector<std::filesystem::path> stack;
    std::unordered_map<std::string, std::uint32_t> visited;
    std::vector<LoadedModule> ordered;

    const std::uint32_t entry_id = VisitFile(canonical_entry, stack, visited, ordered);

    Sha256Hasher hasher;
    for (const auto &mod : ordered) {
        hasher.Update(mod.uri);
        hasher.Update("\0");
        hasher.Update(mod.source_text);
        hasher.Update("\0");
    }

    ModuleDag dag;
    dag.package_root = root_;
    dag.modules = std::move(ordered);
    dag.entry_module = entry_id;
    dag.content_digest = hasher.Finalize();
    return dag;
}

ModuleDag ModuleLoader::LoadFromMemory(std::string_view source, std::string_view uri)
{
    const compiler::SourceOrigin origin{{1U}, std::string(uri)};
    ModuleAst ast = ParseSourceText(source, origin);

    if (!ast.uses.empty()) {
        throw compiler::CompilerError(
            origin, ast.uses.front().span,
            "In-memory single-source compilation cannot resolve file 'use' imports");
    }

    LoadedModule mod;
    mod.id = 0;
    mod.uri = std::string(uri);
    mod.source_text = std::string(source);
    mod.ast = std::move(ast);

    ModuleDag dag;
    dag.package_root = options_.package_root;
    dag.content_digest = Sha256Hasher::Hash(source);
    dag.modules.push_back(std::move(mod));
    dag.entry_module = 0;
    return dag;
}

std::filesystem::path ModuleLoader::ResolveImportPath(const std::filesystem::path &from_file,
                                                      const std::string &import_target,
                                                      const compiler::SourceOrigin &origin,
                                                      compiler::SourceSpan span) const
{
    std::filesystem::path rel = import_target;
    if (rel.extension() != ".prism") {
        rel += ".prism";
    }

    const std::filesystem::path candidate =
        std::filesystem::weakly_canonical(from_file.parent_path() / rel);
    if (!IsWithinRoot(root_, candidate)) {
        throw compiler::CompilerError(origin, span,
                                      "Import path escapes package root: " + import_target);
    }
    if (!std::filesystem::exists(candidate)) {
        throw compiler::CompilerError(origin, span, "Imported module not found: " + import_target);
    }
    return candidate;
}

std::uint32_t ModuleLoader::VisitFile(const std::filesystem::path &path,
                                      std::vector<std::filesystem::path> &stack,
                                      std::unordered_map<std::string, std::uint32_t> &visited,
                                      std::vector<LoadedModule> &ordered)
{
    const std::string key = path.string();
    if (const auto it = visited.find(key); it != visited.end()) {
        return it->second;
    }

    if (std::find(stack.begin(), stack.end(), path) != stack.end()) {
        throw compiler::CompilerError(0, "Cyclic module import detected involving: " + key);
    }
    if (visited.size() + stack.size() >= options_.max_modules) {
        throw compiler::CompilerError(0, "Module count exceeds compile limit");
    }

    stack.push_back(path);

    const std::string source_text = ReadWholeFile(path);
    const std::string relative_uri = std::filesystem::relative(path, root_).generic_string();
    const compiler::SourceOrigin origin{{static_cast<std::uint32_t>(ordered.size() + stack.size())},
                                        relative_uri};
    ModuleAst ast = ParseSourceText(source_text, origin);

    std::unordered_map<std::string, std::uint32_t> import_targets;
    for (const auto &use_decl : ast.uses) {
        const auto dep_path = ResolveImportPath(path, use_decl.target, origin, use_decl.span);
        const std::uint32_t dep_id = VisitFile(dep_path, stack, visited, ordered);
        import_targets[use_decl.target] = dep_id;
    }

    stack.pop_back();

    const std::uint32_t my_id = static_cast<std::uint32_t>(ordered.size());
    visited.emplace(key, my_id);

    LoadedModule mod;
    mod.id = my_id;
    mod.canonical_path = path;
    mod.uri = relative_uri;
    mod.source_text = source_text;
    mod.ast = std::move(ast);
    mod.import_targets = std::move(import_targets);
    ordered.push_back(std::move(mod));
    return my_id;
}

} // namespace prism::lumen
