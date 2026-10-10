#pragma once

#include "prism/runtime/frontend_compilation.hpp"
#include <filesystem>

namespace prism::theme::author_detail {
struct PreparedAuthor {
    runtime::ModuleIndexLease index;
    runtime::FrontendCandidate candidate;

    void Verify() const;
};

PreparedAuthor PrepareSource(std::string_view, runtime::FrontendKind, runtime::CatalogLease,
                             compiler::SourceOrigin);
PreparedAuthor PreparePackage(const std::filesystem::path &, std::string_view,
                              runtime::FrontendKind);
} // namespace prism::theme::author_detail
