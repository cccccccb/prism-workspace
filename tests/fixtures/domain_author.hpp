#pragma once

#include "prism/compiler/lexer.hpp"
#include "prism/runtime/motion_domain_handler.hpp"
#include "prism/runtime/theme_domain_handler.hpp"
#include <cassert>
#include <set>

namespace prism::tests {
// Literal fixtures exercise the domain binder independently of module resolution.
// Production author entry points accept complete module documents only.
inline std::string DomainBody(std::string source, std::string_view alias)
{
    const auto document = runtime::ParseDocument(source);
    assert(document.declarations.size() == 1);
    const auto &entry = std::get<runtime::SyntaxDocumentExport>(document.declarations.front());
    assert(entry.exported && entry.name.text == "Default");
    source = source.substr(entry.root.span.begin.offset,
                           entry.root.span.end.offset - entry.root.span.begin.offset);
    const auto tokens = compiler::Lexer(source, true).Tokenize();
    for (std::size_t i = tokens.size(); i-- > 1;) {
        if (tokens[i - 1].type == compiler::TokenType::Identifier && tokens[i - 1].text == alias &&
            tokens[i].type == compiler::TokenType::Dot) {
            source.erase(tokens[i - 1].span.begin.offset,
                         tokens[i].span.end.offset - tokens[i - 1].span.begin.offset);
        }
    }
    return source;
}

inline std::string DomainDocument(std::string source, const runtime::ModuleId &module)
{
    std::set<std::string> names;
    for (const auto &domain : runtime::StandardDslCatalog()->Domains()) {
        if (domain.key.module == module) {
            names.insert(domain.name);
        }
    }
    const auto tokens = compiler::Lexer(source, true).Tokenize();
    for (std::size_t i = tokens.size(); i-- > 1;) {
        const auto &token = tokens[i - 1];
        if (token.type == compiler::TokenType::Identifier && names.contains(token.text) &&
            (tokens[i].type == compiler::TokenType::OpenParen ||
             tokens[i].type == compiler::TokenType::OpenBrace)) {
            source.insert(token.span.begin.offset, "D.");
        }
    }
    return "import " + module.value + " as D; export document Default {" + source + "}";
}

inline runtime::ThemeDefinition PrepareLiteralTheme(std::string_view source,
                                                    runtime::CatalogLease catalog = {},
                                                    compiler::SourceOrigin origin = {})
{
    if (!catalog) {
        catalog = runtime::StandardDslCatalog();
    }
    const auto syntax = runtime::ParseSyntax(source, origin);
    runtime::LiteralDomainValues values(catalog);
    const auto domain = runtime::DomainBinder(catalog, origin).Bind(syntax, values);
    return runtime::ThemeDomainHandler(origin).Lower(domain, std::move(catalog));
}

inline runtime::MotionDefinition PrepareLiteralMotion(std::string_view source,
                                                      runtime::CatalogLease catalog = {},
                                                      compiler::SourceOrigin origin = {})
{
    if (!catalog) {
        catalog = runtime::StandardDslCatalog();
    }
    const auto syntax = runtime::ParseSyntax(source, origin);
    runtime::LiteralDomainValues values(catalog);
    const auto domain = runtime::DomainBinder(catalog, origin).Bind(syntax, values);
    return runtime::MotionDomainHandler(origin).Lower(domain, std::move(catalog));
}
} // namespace prism::tests
