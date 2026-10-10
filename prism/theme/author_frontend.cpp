#include "author_frontend_p.hpp"
#include <algorithm>
#include <stdexcept>

namespace prism::theme::author_detail {
namespace {
bool PackageId(std::string_view text)
{
    return !text.empty() && text.size() <= 64 && std::all_of(text.begin(), text.end(), [](char c) {
        return c == '_' || c == '-' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9');
    });
}

std::string EntryFile(runtime::FrontendKind kind)
{
    switch (kind) {
    case runtime::FrontendKind::Theme:
        return "theme.prism";
    case runtime::FrontendKind::Motion:
        return "motion.prism";
    default:
        throw std::invalid_argument("Expected a theme or motion author entry");
    }
}

PreparedAuthor Prepare(std::shared_ptr<const runtime::SourceProvider> provider,
                       runtime::CatalogLease catalog, runtime::FrontendKind kind)
{
    runtime::FrontendRequest request;
    request.application = {{"Author"}, provider->Id(), "", {}};
    // Imports remain explicit. The supplied native catalog is the allowed author surface.
    for (const auto &module : catalog->Modules()) {
        request.application.dependencies.push_back(module.id);
    }
    request.entry = {"Default", EntryFile(kind) + "#Default"};
    request.kind = kind;

    runtime::ModuleIndexBuilder builder(std::move(catalog));
    builder.AddProvider(std::move(provider));
    auto index = builder.Freeze();
    runtime::FrontendCompilationLimits limits;
    limits.graph.bytes = contracts::kMaxThemePayload;
    limits.snapshot_bytes = contracts::kMaxThemePayload;

    auto candidate = runtime::PrepareFrontend(index, request, {}, limits);
    return {std::move(index), std::move(candidate)};
}
} // namespace

void PreparedAuthor::Verify() const
{
    candidate.VerifySources(index);
}

PreparedAuthor PrepareSource(std::string_view source, runtime::FrontendKind kind,
                             runtime::CatalogLease catalog, compiler::SourceOrigin origin)
{
    if (source.empty() || source.size() > contracts::kMaxThemePayload ||
        source.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid author source size or NUL");
    }
    if (!catalog) {
        catalog = runtime::StandardDslCatalog();
    }

    auto provider = std::make_shared<const runtime::MemorySourceProvider>(
        runtime::SourceProviderId{"author"},
        std::map<std::string, std::string>{{EntryFile(kind), std::string(source)}},
        origin.uri.empty() ? "memory://author" : origin.uri);
    return Prepare(std::move(provider), std::move(catalog), kind);
}

PreparedAuthor PreparePackage(const std::filesystem::path &root, std::string_view id,
                              runtime::FrontendKind kind)
{
    if (!PackageId(id)) {
        throw std::invalid_argument("Invalid author package ID");
    }
    const auto package = std::filesystem::canonical(root) / id;
    auto provider = std::make_shared<const runtime::DirectorySourceProvider>(
        runtime::SourceProviderId{"author"}, package.string(), package.string());
    return Prepare(std::move(provider), runtime::StandardDslCatalog(), kind);
}
} // namespace prism::theme::author_detail
