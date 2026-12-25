#include "module_loader_p.hpp"

#include "lexer_p.hpp"
#include "parser_p.hpp"
#include "sha256_p.hpp"

#include "prism/compiler/error.hpp"

#include <algorithm>
#include <cstdlib>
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
    root_ = options_.package_root.empty()
                ? std::filesystem::current_path()
                : std::filesystem::weakly_canonical(options_.package_root);
    const compiler::SourceOrigin origin{{1U}, std::string(uri)};
    ModuleAst ast = ParseSourceText(source, origin);

    std::vector<std::filesystem::path> stack;
    std::unordered_map<std::string, std::uint32_t> visited;
    std::vector<LoadedModule> ordered;
    std::unordered_map<std::string, std::uint32_t> import_targets;

    for (const auto &use_decl : ast.uses) {
        if (!use_decl.target.starts_with("prism::")) {
            throw compiler::CompilerError(
                origin, use_decl.span,
                "In-memory single-source compilation only supports 'prism::' stdlib imports");
        }
        const auto dep_path = ResolveImportPath({}, use_decl.target, origin, use_decl.span);
        const std::uint32_t dep_id = VisitFile(dep_path, stack, visited, ordered);
        import_targets[use_decl.target] = dep_id;
    }

    const std::uint32_t entry_id = static_cast<std::uint32_t>(ordered.size());
    LoadedModule mod;
    mod.id = entry_id;
    mod.uri = std::string(uri);
    mod.source_text = std::string(source);
    mod.ast = std::move(ast);
    mod.import_targets = std::move(import_targets);
    ordered.push_back(std::move(mod));

    Sha256Hasher hasher;
    for (const auto &m : ordered) {
        hasher.Update(m.uri);
        hasher.Update("\0");
        hasher.Update(m.source_text);
        hasher.Update("\0");
    }

    ModuleDag dag;
    dag.package_root = options_.package_root;
    dag.content_digest = hasher.Finalize();
    dag.modules = std::move(ordered);
    dag.entry_module = entry_id;
    return dag;
}

static std::filesystem::path ResolveStdRoot(const std::filesystem::path &configured,
                                            const std::filesystem::path &package_root)
{
    std::error_code ec;
    if (!configured.empty() && std::filesystem::is_directory(configured, ec) && !ec) {
        return std::filesystem::weakly_canonical(configured);
    }
    if (const char *env = std::getenv("PRISM_STD_ROOT"); env && *env) {
        const std::filesystem::path p(env);
        if (std::filesystem::is_directory(p, ec) && !ec) {
            return std::filesystem::weakly_canonical(p);
        }
    }
    // Walk up from package_root to find workspace resources/std in source tree builds.
    std::filesystem::path walk = package_root;
    for (int depth = 0; depth < 6 && !walk.empty(); ++depth) {
        const auto cand = walk / "resources/std";
        if (std::filesystem::is_directory(cand, ec) && !ec) {
            return std::filesystem::weakly_canonical(cand);
        }
        const auto parent = walk.parent_path();
        if (parent == walk) {
            break;
        }
        walk = parent;
    }
    const auto exe = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec) {
        const auto sibling = exe.parent_path().parent_path() / "share/prism/std";
        if (std::filesystem::is_directory(sibling, ec) && !ec) {
            return std::filesystem::weakly_canonical(sibling);
        }
    }
    const std::filesystem::path sys("/usr/share/prism/std");
    if (std::filesystem::is_directory(sys, ec) && !ec) {
        return std::filesystem::weakly_canonical(sys);
    }
    return {};
}

std::filesystem::path ModuleLoader::ResolveImportPath(const std::filesystem::path &from_file,
                                                      const std::string &import_target,
                                                      const compiler::SourceOrigin &origin,
                                                      compiler::SourceSpan span) const
{
    constexpr std::string_view kPrismStdPrefix = "prism::";
    if (import_target.starts_with(kPrismStdPrefix)) {
        const auto std_root = ResolveStdRoot(options_.std_root, root_);
        if (std_root.empty()) {
            throw compiler::CompilerError(
                origin, span, "Cannot resolve standard library import: " + import_target);
        }
        std::string sub = import_target.substr(kPrismStdPrefix.size());
        std::filesystem::path rel;
        std::size_t pos = 0;
        while (pos < sub.size()) {
            const std::size_t next = sub.find("::", pos);
            const std::string part =
                next == std::string::npos ? sub.substr(pos) : sub.substr(pos, next - pos);
            if (part.empty() || part == "." || part == ".." ||
                part.find('/') != std::string::npos) {
                throw compiler::CompilerError(origin, span,
                                              "Invalid standard library path: " + import_target);
            }
            rel /= part;
            if (next == std::string::npos) {
                break;
            }
            pos = next + 2U;
        }
        rel += ".prism";
        const auto candidate = std::filesystem::weakly_canonical(std_root / rel);
        if (!IsWithinRoot(std_root, candidate) || !std::filesystem::exists(candidate)) {
            throw compiler::CompilerError(origin, span,
                                          "Standard library module not found: " + import_target);
        }
        return candidate;
    }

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
    const std::string relative_uri = (!root_.empty() && IsWithinRoot(root_, path))
                                         ? std::filesystem::relative(path, root_).generic_string()
                                         : path.generic_string();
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
