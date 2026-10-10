#include "prism/theme/motion_compiler.hpp"
#include "author_frontend_p.hpp"
#include <stdexcept>
#include <string>
#include <utility>

namespace prism::theme {
runtime::MotionDefinition PrepareMotion(std::string_view source, runtime::CatalogLease catalog,
                                        compiler::SourceOrigin origin)
{
    const auto prepared = author_detail::PrepareSource(source, runtime::FrontendKind::Motion,
                                                       std::move(catalog), std::move(origin));
    return std::get<runtime::MotionDefinition>(prepared.candidate.Payload());
}

contracts::MotionSet CompileMotion(std::string_view source)
{
    return PrepareMotion(source).Value();
}

contracts::MotionSet LoadMotion(const std::filesystem::path &root, std::string_view id)
{
    const auto prepared = author_detail::PreparePackage(root, id, runtime::FrontendKind::Motion);
    const auto &definition = std::get<runtime::MotionDefinition>(prepared.candidate.Payload());
    if (definition.Value().id != id) {
        throw std::invalid_argument("Motion package ID does not match directory");
    }
    prepared.Verify();
    return definition.Value();
}
} // namespace prism::theme
