#include "prism/theme/motion_compiler.hpp"
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace prism::theme {
runtime::MotionDefinition PrepareMotion(std::string_view source, runtime::CatalogLease catalog,
                                        compiler::SourceOrigin origin)
{
    if (source.empty() || source.size() > 65536 || source.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid Motion source size or NUL");
    }
    if (!catalog) {
        catalog = runtime::StandardDslCatalog();
    }
    const auto syntax = runtime::ParseSyntax(source, origin);
    runtime::LiteralDomainValues values(catalog);
    const auto domain = runtime::DomainBinder(catalog, origin).Bind(syntax, values);
    return runtime::MotionDomainHandler(origin).Lower(domain, std::move(catalog));
}

contracts::MotionSet CompileMotion(std::string_view source)
{
    return PrepareMotion(source).Value();
}

contracts::MotionSet LoadMotion(const std::filesystem::path &root, std::string_view id)
{
    if (!contracts::ValidMotionName(id) || id.find('.') != std::string_view::npos) {
        throw std::invalid_argument("Invalid motion package ID");
    }
    const auto base = std::filesystem::canonical(root);
    const auto file = std::filesystem::canonical(base / id / "motion.prism");
    const auto relative = file.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..") {
        throw std::invalid_argument("Motion package escapes its root");
    }
    const auto size = std::filesystem::file_size(file);
    if (!size || size > 65536) {
        throw std::invalid_argument("Motion package exceeds size limit");
    }
    std::ifstream input(file, std::ios::binary);
    std::string source(size, '\0');
    if (!input.read(source.data(), source.size())) {
        throw std::invalid_argument("Cannot read motion package");
    }

    const auto definition = PrepareMotion(source, {}, {{1}, file.string()});
    if (definition.Value().id != id) {
        throw std::invalid_argument("Motion package ID does not match directory");
    }
    return definition.Value();
}
} // namespace prism::theme
