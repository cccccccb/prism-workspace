#pragma once
#include "prism/runtime/dsl_module.hpp"

namespace prism::runtime::module_detail {
struct DeclarationInfo {
    SyntaxName name;
    ModuleSymbolKind kind;
    bool exported{};
    bool implicit{};
};

DeclarationInfo Describe(const SyntaxDeclaration &declaration);
ModuleSymbol PublicFileSymbol(const ResolvedModuleGraph &graph, SourceId file,
                              const SyntaxName &name, SourceOrigin origin);
} // namespace prism::runtime::module_detail
