#pragma once
#include "prism/compiler/lexer.hpp"
#include "prism/runtime/dsl_syntax.hpp"
#include <unordered_set>

namespace prism::runtime::syntax_detail {
class DocumentParser {
public:
    DocumentParser(std::vector<compiler::Token> tokens, SourceOrigin origin);
    SyntaxDocument Parse();

private:
    const compiler::Token &Current() const;
    const compiler::Token &Next() const;
    bool Is(compiler::TokenType type) const;
    bool Keyword(std::string_view word) const;
    bool Match(compiler::TokenType type);
    bool MatchKeyword(std::string_view word);
    compiler::Token Require(compiler::TokenType type, const std::string &message);
    void RequireKeyword(std::string_view word);
    [[noreturn]] void Error(const std::string &message) const;
    [[noreturn]] void ErrorAt(SourceSpan span, const std::string &message) const;
    SourceSpan ThroughPrevious(SourceSpan start) const;
    SyntaxName ParseIdentifier();
    SyntaxName ParseName();
    void ParseNameTail(SyntaxName &name);
    SyntaxValue ParseValue(unsigned depth, bool constant);
    std::vector<SyntaxArgument> ParseArguments(unsigned depth);
    SyntaxNode ParseNode(unsigned depth = 0);
    SyntaxImport ParseImport();
    SyntaxDeclaration ParseDeclaration();
    std::vector<SyntaxParameter> ParseParameters();
    SyntaxNode ParseBody();
    void RegisterName(const SyntaxName &name);

    std::vector<compiler::Token> tokens_;
    SourceOrigin origin_;
    std::size_t index_{0};
    std::size_t node_count_{0};
    std::size_t argument_count_{0};
    std::size_t value_count_{0};
    std::unordered_set<std::string> names_;
};
} // namespace prism::runtime::syntax_detail
