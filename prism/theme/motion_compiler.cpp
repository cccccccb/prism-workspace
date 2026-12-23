#include "prism/theme/motion_compiler.hpp"
#include "author_frontend_p.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::theme {
namespace {

constexpr std::size_t kMaxMotionExtendsDepth = 8;

struct LoadedMotionLayer {
    author_detail::PreparedAuthor prepared;
    std::filesystem::path root;
};

using LayerCache = std::unordered_map<std::string, LoadedMotionLayer>;

void AppendUniqueMotionDir(std::vector<std::filesystem::path> &out,
                           const std::filesystem::path &dir)
{
    if (dir.empty()) {
        return;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return;
    }
    const auto canonical = std::filesystem::canonical(dir, ec);
    if (ec) {
        return;
    }
    if (std::find(out.begin(), out.end(), canonical) == out.end()) {
        out.push_back(canonical);
    }
}

std::vector<std::filesystem::path> CanonicalizeRoots(std::span<const std::filesystem::path> roots)
{
    std::vector<std::filesystem::path> out;
    out.reserve(roots.size());
    for (const auto &root : roots) {
        AppendUniqueMotionDir(out, root);
    }
    return out;
}

const std::filesystem::path *
FindMotionRootCanonical(std::span<const std::filesystem::path> canonical_roots, std::string_view id)
{
    for (const auto &root : canonical_roots) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(root / id / "motion.prism", ec)) {
            return &root;
        }
    }
    return nullptr;
}

const LoadedMotionLayer &LoadSingleLayer(std::span<const std::filesystem::path> canonical_roots,
                                         const std::string &id, LayerCache &cache)
{
    const auto existing = cache.find(id);
    if (existing != cache.end()) {
        return existing->second;
    }

    const auto *found_root = FindMotionRootCanonical(canonical_roots, id);
    if (!found_root) {
        throw std::invalid_argument("MotionSet package not found: " + id);
    }
    auto prepared = author_detail::PreparePackage(*found_root, id, runtime::FrontendKind::Motion);
    const auto &def = std::get<runtime::MotionDefinition>(prepared.candidate.Payload());
    if (def.Id() != id) {
        throw std::invalid_argument("Motion package ID does not match directory");
    }
    const auto [it, _] = cache.emplace(id, LoadedMotionLayer{std::move(prepared), *found_root});
    return it->second;
}

std::vector<const LoadedMotionLayer *>
ResolveMotionChain(std::span<const std::filesystem::path> canonical_roots, std::string_view id,
                   LayerCache &cache)
{
    std::vector<const LoadedMotionLayer *> reversed;
    std::set<std::string> visited;
    std::string current_id(id);

    while (true) {
        if (reversed.size() >= kMaxMotionExtendsDepth) {
            throw std::invalid_argument("Motion inheritance depth exceeded: " + std::string(id));
        }
        if (!visited.insert(current_id).second) {
            throw std::invalid_argument("Motion inheritance cycle detected: " + current_id);
        }

        const auto &layer = LoadSingleLayer(canonical_roots, current_id, cache);
        const auto &def = std::get<runtime::MotionDefinition>(layer.prepared.candidate.Payload());
        reversed.push_back(&layer);
        if (!def.ExtendsId()) {
            break;
        }
        current_id = *def.ExtendsId();
    }

    std::reverse(reversed.begin(), reversed.end());
    return reversed;
}

} // namespace

runtime::MotionDefinition PrepareMotion(std::string_view source, runtime::CatalogLease catalog,
                                        compiler::SourceOrigin origin)
{
    const auto prepared = author_detail::PrepareSource(source, runtime::FrontendKind::Motion,
                                                       std::move(catalog), std::move(origin));
    return std::get<runtime::MotionDefinition>(prepared.candidate.Payload());
}

contracts::MotionSet CompileMotion(std::string_view source)
{
    const auto def = PrepareMotion(source);
    if (def.ExtendsId()) {
        throw std::invalid_argument("Derived MotionSet requires LoadMotionFromRoots: " + def.Id());
    }
    return def.Value();
}

contracts::MotionSet LoadMotionFromRoots(std::span<const std::filesystem::path> roots,
                                         std::string_view id)
{
    const auto canonical_roots = CanonicalizeRoots(roots);
    LayerCache cache;
    const auto chain = ResolveMotionChain(canonical_roots, id, cache);

    std::vector<const runtime::MotionDefinition *> defs;
    defs.reserve(chain.size());
    for (const auto *layer : chain) {
        defs.push_back(&std::get<runtime::MotionDefinition>(layer->prepared.candidate.Payload()));
    }

    contracts::MotionSet compiled;
    if (defs.size() == 1) {
        compiled = defs.front()->Value();
    } else {
        const compiler::SourceOrigin origin{{},
                                            chain.back()->prepared.candidate.Source().source_path};
        compiled = runtime::MotionDomainHandler(origin).CompileChain(defs);
    }
    for (const auto *layer : chain) {
        layer->prepared.Verify();
    }
    return compiled;
}

contracts::MotionSet LoadMotion(const std::filesystem::path &root, std::string_view id)
{
    const std::array<std::filesystem::path, 1> single{root};
    return LoadMotionFromRoots(single, id);
}

std::vector<MotionDescriptor> ListMotions(std::span<const std::filesystem::path> roots)
{
    const auto canonical_roots = CanonicalizeRoots(roots);
    LayerCache cache;
    std::vector<MotionDescriptor> result;
    std::set<std::string> seen_ids;

    for (const auto &canonical_root : canonical_roots) {
        std::error_code ec;
        for (const auto &entry : std::filesystem::directory_iterator(canonical_root, ec)) {
            if (ec || !entry.is_directory(ec)) {
                continue;
            }
            const auto id = entry.path().filename().string();
            if (seen_ids.contains(id) ||
                !std::filesystem::is_regular_file(entry.path() / "motion.prism", ec)) {
                continue;
            }
            try {
                const auto chain = ResolveMotionChain(canonical_roots, id, cache);
                std::vector<const runtime::MotionDefinition *> defs;
                defs.reserve(chain.size());
                for (const auto *layer : chain) {
                    defs.push_back(
                        &std::get<runtime::MotionDefinition>(layer->prepared.candidate.Payload()));
                }
                const contracts::MotionSet *compiled_ptr = nullptr;
                contracts::MotionSet merged_holder;
                if (defs.size() == 1) {
                    compiled_ptr = &defs.front()->Value();
                } else {
                    const compiler::SourceOrigin origin{
                        {}, chain.back()->prepared.candidate.Source().source_path};
                    merged_holder = runtime::MotionDomainHandler(origin).CompileChain(defs);
                    compiled_ptr = &merged_holder;
                }
                const auto &compiled = *compiled_ptr;

                MotionDescriptor desc;
                desc.id = compiled.id;
                desc.extends_id = defs.back()->ExtendsId();
                desc.reduced_motion = contracts::IsReducedMotion(compiled);
                desc.source_root = canonical_root;
                desc.transitions.reserve(compiled.transitions.size());
                for (const auto &t : compiled.transitions) {
                    desc.transitions.push_back(t.name);
                }
                desc.choreographies.reserve(compiled.choreographies.size());
                for (const auto &c : compiled.choreographies) {
                    desc.choreographies.push_back(c.name);
                }
                seen_ids.insert(id);
                result.push_back(std::move(desc));
            } catch (const std::exception &) {
                continue;
            }
        }
    }

    std::sort(result.begin(), result.end(),
              [](const MotionDescriptor &a, const MotionDescriptor &b) { return a.id < b.id; });
    return result;
}

std::vector<std::filesystem::path>
DefaultMotionSearchRoots(const std::filesystem::path &primary_root)
{
    std::vector<std::filesystem::path> roots;
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        AppendUniqueMotionDir(roots, std::filesystem::path(xdg) / "prism/motions");
    } else if (const char *home = std::getenv("HOME"); home && *home) {
        AppendUniqueMotionDir(roots, std::filesystem::path(home) / ".local/share/prism/motions");
    }
    if (!primary_root.empty()) {
        AppendUniqueMotionDir(roots, primary_root);
    }
    AppendUniqueMotionDir(roots, DefaultMotionRoot());
    return roots;
}

std::filesystem::path SiblingMotionsRoot(const std::filesystem::path &themes_root)
{
    if (themes_root.empty()) {
        return {};
    }
    const auto norm = themes_root.lexically_normal();
    const auto base = norm.filename().empty() ? norm.parent_path() : norm;
    return base.parent_path() / "motions";
}

std::filesystem::path DefaultMotionRoot()
{
    const auto executable = std::filesystem::canonical("/proc/self/exe");
    return executable.parent_path().parent_path() / "share/prism/motions";
}

} // namespace prism::theme
