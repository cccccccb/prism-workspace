#include "prism/theme/compiler.hpp"
#include "author_frontend_p.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <algorithm>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <vector>

namespace prism::theme {
namespace {
constexpr std::size_t kMaxExtendsDepth = 8;

struct LoadedThemeLayer {
    author_detail::PreparedAuthor prepared;
    std::filesystem::path root;
};

std::optional<std::filesystem::path> FindPackageRoot(std::span<const std::filesystem::path> roots,
                                                     std::string_view id,
                                                     std::string_view entry_file)
{
    for (const auto &root : roots) {
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec)) {
            continue;
        }
        const auto candidate = root / id / entry_file;
        if (std::filesystem::is_regular_file(candidate, ec)) {
            return std::filesystem::canonical(root, ec);
        }
    }
    return std::nullopt;
}

std::vector<LoadedThemeLayer> LoadThemeChain(std::span<const std::filesystem::path> roots,
                                             std::string_view id)
{
    std::vector<LoadedThemeLayer> reversed;
    std::set<std::string> visited;
    std::string current_id(id);

    while (true) {
        if (reversed.size() >= kMaxExtendsDepth) {
            throw std::invalid_argument("Theme inheritance depth exceeded: " + std::string(id));
        }
        if (!visited.insert(current_id).second) {
            throw std::invalid_argument("Theme inheritance cycle detected: " + current_id);
        }

        const auto found_root = FindPackageRoot(roots, current_id, "theme.prism");
        if (!found_root) {
            throw std::invalid_argument("Theme package not found: " + current_id);
        }
        auto prepared =
            author_detail::PreparePackage(*found_root, current_id, runtime::FrontendKind::Theme);
        const auto &def = std::get<runtime::ThemeDefinition>(prepared.candidate.Payload());
        if (def.Id() != current_id) {
            throw std::invalid_argument("Theme package ID does not match its directory");
        }
        const auto next_parent = def.ExtendsId();
        reversed.push_back({std::move(prepared), *found_root});
        if (!next_parent) {
            break;
        }
        current_id = *next_parent;
    }

    std::reverse(reversed.begin(), reversed.end());
    return reversed;
}

author_detail::PreparedAuthor LoadMotionForRoots(std::span<const std::filesystem::path> theme_roots,
                                                 std::string_view motion_id)
{
    std::vector<std::filesystem::path> motion_roots;
    for (const auto &root : theme_roots) {
        std::error_code ec;
        const auto canonical = std::filesystem::canonical(root, ec);
        if (!ec) {
            motion_roots.push_back(canonical.parent_path() / "motions");
        }
    }
    std::error_code ec;
    const auto fallback = DefaultThemeRoot().parent_path() / "motions";
    if (std::filesystem::is_directory(fallback, ec)) {
        motion_roots.push_back(fallback);
    }

    const auto found = FindPackageRoot(motion_roots, motion_id, "motion.prism");
    if (!found) {
        throw std::invalid_argument("MotionSet package not found: " + std::string(motion_id));
    }
    auto prepared = author_detail::PreparePackage(*found, motion_id, runtime::FrontendKind::Motion);
    const auto &motion = std::get<runtime::MotionDefinition>(prepared.candidate.Payload());
    if (motion.Value().id != motion_id) {
        throw std::invalid_argument("Motion package ID does not match its directory");
    }
    return prepared;
}

void AppendUniqueDir(std::vector<std::filesystem::path> &out, const std::filesystem::path &dir)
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
} // namespace

runtime::ThemeDefinition PrepareTheme(std::string_view source, runtime::CatalogLease catalog,
                                      compiler::SourceOrigin origin)
{
    const auto prepared = author_detail::PrepareSource(source, runtime::FrontendKind::Theme,
                                                       std::move(catalog), std::move(origin));
    return std::get<runtime::ThemeDefinition>(prepared.candidate.Payload());
}

contracts::ThemeSnapshot CompileTheme(std::string_view source, std::uint64_t generation,
                                      std::string_view color_scheme,
                                      const contracts::MotionSet *motion)
{
    const auto definition = PrepareTheme(source);
    return runtime::ThemeDomainHandler({}).Compile(definition, generation, color_scheme, motion);
}

contracts::ThemeSnapshot LoadThemeFromRoots(std::span<const std::filesystem::path> roots,
                                            std::string_view id, std::uint64_t generation,
                                            std::string_view color_scheme)
{
    const auto chain = LoadThemeChain(roots, id);
    std::vector<const runtime::ThemeDefinition *> defs;
    defs.reserve(chain.size());
    for (const auto &layer : chain) {
        defs.push_back(&std::get<runtime::ThemeDefinition>(layer.prepared.candidate.Payload()));
    }

    const compiler::SourceOrigin origin{{}, chain.back().prepared.candidate.Source().source_path};
    const runtime::ThemeDomainHandler handler(origin);
    const auto meta = handler.InspectChain(defs);
    const auto motion_prepared = LoadMotionForRoots(roots, meta.motion_id);
    const auto &motion = std::get<runtime::MotionDefinition>(motion_prepared.candidate.Payload());

    for (const auto &layer : chain) {
        layer.prepared.Verify();
    }
    motion_prepared.Verify();

    if (defs.size() == 1) {
        return handler.Compile(*defs.front(), generation, color_scheme, &motion.Value());
    }
    return handler.CompileChain(defs, generation, color_scheme, &motion.Value());
}

contracts::ThemeSnapshot LoadTheme(const std::filesystem::path &root, std::string_view id,
                                   std::uint64_t generation, std::string_view color_scheme)
{
    const std::array<std::filesystem::path, 1> single{root};
    return LoadThemeFromRoots(single, id, generation, color_scheme);
}

std::vector<ThemeDescriptor> ListThemes(std::span<const std::filesystem::path> roots)
{
    std::vector<ThemeDescriptor> result;
    std::set<std::string> seen_ids;

    for (const auto &root : roots) {
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec)) {
            continue;
        }
        const auto canonical_root = std::filesystem::canonical(root, ec);
        if (ec) {
            continue;
        }
        for (const auto &entry : std::filesystem::directory_iterator(canonical_root, ec)) {
            if (ec || !entry.is_directory(ec)) {
                continue;
            }
            const auto id = entry.path().filename().string();
            if (seen_ids.contains(id) ||
                !std::filesystem::is_regular_file(entry.path() / "theme.prism", ec)) {
                continue;
            }
            try {
                const auto chain = LoadThemeChain(roots, id);
                std::vector<const runtime::ThemeDefinition *> defs;
                defs.reserve(chain.size());
                for (const auto &layer : chain) {
                    defs.push_back(
                        &std::get<runtime::ThemeDefinition>(layer.prepared.candidate.Payload()));
                }
                const compiler::SourceOrigin origin{
                    {}, chain.back().prepared.candidate.Source().source_path};
                const auto meta = runtime::ThemeDomainHandler(origin).InspectChain(defs);
                seen_ids.insert(id);
                result.push_back({meta.id, meta.name, meta.extends_id, meta.motion_id,
                                  meta.icon_theme, meta.palettes, canonical_root});
            } catch (const std::exception &) {
                continue;
            }
        }
    }

    std::sort(result.begin(), result.end(),
              [](const ThemeDescriptor &a, const ThemeDescriptor &b) { return a.id < b.id; });
    return result;
}

std::vector<std::filesystem::path>
DefaultThemeSearchRoots(const std::filesystem::path &primary_root)
{
    std::vector<std::filesystem::path> roots;
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        AppendUniqueDir(roots, std::filesystem::path(xdg) / "prism/themes");
    } else if (const char *home = std::getenv("HOME"); home && *home) {
        AppendUniqueDir(roots, std::filesystem::path(home) / ".local/share/prism/themes");
    }
    if (!primary_root.empty()) {
        AppendUniqueDir(roots, primary_root);
    }
    AppendUniqueDir(roots, DefaultThemeRoot());
    return roots;
}

std::filesystem::path DefaultThemeRoot()
{
    const auto executable = std::filesystem::canonical("/proc/self/exe");
    return executable.parent_path().parent_path() / "share/prism/themes";
}
} // namespace prism::theme
