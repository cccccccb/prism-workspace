#include "prism/theme/compiler.hpp"
#include "author_frontend_p.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <stdexcept>

namespace prism::theme {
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

contracts::ThemeSnapshot LoadTheme(const std::filesystem::path &root, std::string_view id,
                                   std::uint64_t generation, std::string_view color_scheme)
{
    const auto prepared = author_detail::PreparePackage(root, id, runtime::FrontendKind::Theme);
    const auto &definition = std::get<runtime::ThemeDefinition>(prepared.candidate.Payload());
    if (definition.Id() != id) {
        throw std::invalid_argument("Theme package ID does not match its directory");
    }
    const auto motion_prepared =
        author_detail::PreparePackage(std::filesystem::canonical(root).parent_path() / "motions",
                                      definition.MotionId(), runtime::FrontendKind::Motion);
    const auto &motion = std::get<runtime::MotionDefinition>(motion_prepared.candidate.Payload());
    if (motion.Value().id != definition.MotionId()) {
        throw std::invalid_argument("Motion package ID does not match its directory");
    }

    prepared.Verify();
    motion_prepared.Verify();
    const compiler::SourceOrigin origin{{}, prepared.candidate.Source().source_path};
    return runtime::ThemeDomainHandler(origin).Compile(definition, generation, color_scheme,
                                                       &motion.Value());
}

std::filesystem::path DefaultThemeRoot()
{
    const auto executable = std::filesystem::canonical("/proc/self/exe");
    return executable.parent_path().parent_path() / "share/prism/themes";
}
} // namespace prism::theme
