#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace prism::theme {
namespace {
bool PackageId(std::string_view text)
{
    return !text.empty() && text.size() <= 64 && std::all_of(text.begin(), text.end(), [](char c) {
        return c == '_' || c == '-' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9');
    });
}
} // namespace

runtime::ThemeDefinition PrepareTheme(std::string_view source, runtime::CatalogLease catalog,
                                      compiler::SourceOrigin origin)
{
    if (source.empty() || source.size() > contracts::kMaxThemePayload ||
        source.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Theme source is empty, oversized or contains NUL");
    }
    if (!catalog) {
        catalog = runtime::StandardDslCatalog();
    }
    const auto syntax = runtime::ParseSyntax(source, origin);
    runtime::LiteralDomainValues values(catalog);
    const auto domain = runtime::DomainBinder(catalog, origin).Bind(syntax, values);
    return runtime::ThemeDomainHandler(origin).Lower(domain, std::move(catalog));
}

contracts::ThemeSnapshot CompileTheme(std::string_view source, std::uint64_t generation,
                                      std::string_view color_scheme,
                                      const contracts::MotionSet *motion)
{
    const auto definition = PrepareTheme(source);
    return runtime::ThemeDomainHandler({}).Compile(definition, generation, color_scheme, motion);
}

contracts::ThemeSnapshot LoadTheme(const std::filesystem::path &root, std::string_view id,
                                   std::uint64_t generation, std::string_view color_scheme)
{
    if (!PackageId(id)) {
        throw std::invalid_argument("Invalid theme package ID");
    }
    const auto base = std::filesystem::canonical(root);
    const auto file = std::filesystem::canonical(base / std::string(id) / "theme.prism");
    auto a = base.begin(), b = file.begin();
    for (; a != base.end() && b != file.end() && *a == *b; ++a, ++b) {
    }
    if (a != base.end() || b == file.end()) {
        throw std::invalid_argument("Theme package escapes its root");
    }
    const auto size = std::filesystem::file_size(file);
    if (!size || size > contracts::kMaxThemePayload) {
        throw std::invalid_argument("Theme package size exceeds limit");
    }
    std::ifstream input(file, std::ios::binary);
    std::string source(size, '\0');
    if (!input.read(source.data(), source.size())) {
        throw std::invalid_argument("Cannot read theme package");
    }

    const compiler::SourceOrigin origin{{1}, file.string()};
    const auto definition = PrepareTheme(source, {}, origin);
    if (definition.Id() != id) {
        throw std::invalid_argument("Theme package ID does not match its directory");
    }
    const auto motion = LoadMotion(base.parent_path() / "motions", definition.MotionId());
    return runtime::ThemeDomainHandler(origin).Compile(definition, generation, color_scheme,
                                                       &motion);
}

std::filesystem::path DefaultThemeRoot()
{
    const auto executable = std::filesystem::canonical("/proc/self/exe");
    return executable.parent_path().parent_path() / "share/prism/themes";
}
} // namespace prism::theme
