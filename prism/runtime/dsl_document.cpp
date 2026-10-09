#include "dsl_syntax_p.hpp"
#include "prism/compiler/error.hpp"
#include <utility>

namespace prism::runtime::syntax_detail {
using compiler::Token;
using compiler::TokenType;

DocumentParser::DocumentParser(std::vector<Token> tokens, SourceOrigin origin)
    : tokens_(std::move(tokens)), origin_(std::move(origin))
{
}

const Token &DocumentParser::Current() const
{
    return tokens_.at(index_);
}

const Token &DocumentParser::Next() const
{
    return tokens_.at(index_ + 1);
}

bool DocumentParser::Is(TokenType type) const
{
    return Current().type == type;
}

bool DocumentParser::Keyword(std::string_view word) const
{
    return Is(TokenType::Identifier) && Current().text == word;
}

bool DocumentParser::Match(TokenType type)
{
    if (!Is(type)) {
        return false;
    }
    ++index_;
    return true;
}

bool DocumentParser::MatchKeyword(std::string_view word)
{
    if (!Keyword(word)) {
        return false;
    }
    ++index_;
    return true;
}

Token DocumentParser::Require(TokenType type, const std::string &message)
{
    if (!Is(type)) {
        Error(message);
    }
    return tokens_[index_++];
}

void DocumentParser::RequireKeyword(std::string_view word)
{
    if (!MatchKeyword(word)) {
        Error("expected '" + std::string(word) + "'");
    }
}

[[noreturn]] void DocumentParser::Error(const std::string &message) const
{
    ErrorAt(Current().span, message);
}

[[noreturn]] void DocumentParser::ErrorAt(SourceSpan span, const std::string &message) const
{
    throw compiler::CompilerError(origin_, span, message);
}

SourceSpan DocumentParser::ThroughPrevious(SourceSpan start) const
{
    start.end = tokens_.at(index_ - 1).span.end;
    return start;
}

SyntaxName DocumentParser::ParseIdentifier()
{
    const auto token = Require(TokenType::Identifier, "expected identifier");
    if (token.text == "true" || token.text == "false") {
        ErrorAt(token.span, "reserved word cannot be an identifier");
    }
    return {token.text, token.span};
}

void DocumentParser::ParseNameTail(SyntaxName &name)
{
    while (Match(TokenType::Dot)) {
        const auto part = ParseIdentifier();
        name.text += "." + part.text;
        name.span.end = part.span.end;
    }
}

SyntaxName DocumentParser::ParseName()
{
    auto name = ParseIdentifier();
    ParseNameTail(name);
    return name;
}

void DocumentParser::RegisterName(const SyntaxName &name)
{
    if (!names_.insert(name.text).second) {
        ErrorAt(name.span, "duplicate declaration or import alias: " + name.text);
    }
}

SyntaxImport DocumentParser::ParseImport()
{
    const auto start = Current().span;
    RequireKeyword("import");
    SyntaxImport result;
    const bool resource = MatchKeyword("resource");
    if (Is(TokenType::StringLiteral)) {
        const auto token = Require(TokenType::StringLiteral, "expected import target");
        result.target = {token.text, token.span};
        result.kind = resource ? SyntaxImportKind::Resource : SyntaxImportKind::Source;
    } else {
        result.target = ParseName();
        result.kind = resource ? SyntaxImportKind::Resource : SyntaxImportKind::Module;
    }
    RequireKeyword("as");
    result.alias = ParseIdentifier();
    RegisterName(result.alias);
    Require(TokenType::Semicolon, "expected ';' after import");
    result.span = ThroughPrevious(start);
    return result;
}

std::vector<SyntaxParameter> DocumentParser::ParseParameters()
{
    Require(TokenType::OpenParen, "expected '(' before parameters");
    std::vector<SyntaxParameter> parameters;
    std::unordered_set<std::string> names;
    while (!Is(TokenType::CloseParen)) {
        const auto start = Current().span;
        SyntaxParameter parameter;
        parameter.name = ParseIdentifier();
        if (!names.insert(parameter.name.text).second) {
            ErrorAt(parameter.name.span, "duplicate parameter: " + parameter.name.text);
        }
        Require(TokenType::Colon, "expected ':' after parameter name");
        parameter.type = ParseName();
        if (Match(TokenType::Equal)) {
            parameter.default_value = ParseValue(0, true);
        }
        parameter.span = ThroughPrevious(start);
        parameters.push_back(std::move(parameter));
        if (!Match(TokenType::Comma)) {
            break;
        }
    }
    Require(TokenType::CloseParen, "expected ')' after parameters");
    return parameters;
}

SyntaxNode DocumentParser::ParseBody()
{
    Require(TokenType::OpenBrace, "expected '{' before declaration body");
    auto root = ParseNode();
    Require(TokenType::CloseBrace, "expected '}' after single declaration root");
    return root;
}

SyntaxDeclaration DocumentParser::ParseDeclaration()
{
    const auto start = Current().span;
    const bool exported = MatchKeyword("export");
    if (MatchKeyword("component")) {
        SyntaxComponent result;
        result.exported = exported;
        result.name = ParseIdentifier();
        RegisterName(result.name);
        result.parameters = ParseParameters();
        result.root = ParseBody();
        result.span = ThroughPrevious(start);
        return result;
    }
    if (MatchKeyword("const")) {
        SyntaxConstant result;
        result.exported = exported;
        result.name = ParseIdentifier();
        RegisterName(result.name);
        Require(TokenType::Colon, "expected ':' after constant name");
        result.type = ParseName();
        Require(TokenType::Equal, "expected '=' before constant value");
        result.value = ParseValue(0, true);
        Require(TokenType::Semicolon, "expected ';' after constant");
        result.span = ThroughPrevious(start);
        return result;
    }
    if (MatchKeyword("document")) {
        SyntaxDocumentExport result;
        result.exported = exported;
        result.name = ParseIdentifier();
        RegisterName(result.name);
        if (Is(TokenType::OpenParen)) {
            result.models = ParseParameters();
        }
        result.root = ParseBody();
        result.span = ThroughPrevious(start);
        return result;
    }
    Error("expected component, const or document declaration");
}

SyntaxDocument DocumentParser::Parse()
{
    SyntaxDocument document;
    document.origin = origin_;
    document.span = {origin_.id, {0, 1, 1}, tokens_.back().span.end};
    while (Keyword("import")) {
        document.imports.push_back(ParseImport());
    }
    if (Is(TokenType::EndOfFile)) {
        Error("expected declaration or root component");
    }

    if (!Keyword("export") && !Keyword("component") && !Keyword("const") && !Keyword("document")) {
        auto root = ParseNode();
        const auto span = root.span;
        document.declarations.push_back(SyntaxDocumentExport{
            {"Default", root.name_span}, true, true, std::move(root), span, {}});
        Require(TokenType::EndOfFile, "unexpected input after root component");
        return document;
    }
    while (!Is(TokenType::EndOfFile)) {
        if (Keyword("import")) {
            Error("imports must precede declarations");
        }
        document.declarations.push_back(ParseDeclaration());
    }
    return document;
}
} // namespace prism::runtime::syntax_detail

namespace prism::runtime {
SyntaxDocument ParseDocument(std::string_view source, SourceOrigin origin)
{
    if (source.size() > 1024 * 1024) {
        throw compiler::CompilerError(origin, {origin.id, {}, {}},
                                      "DSL source exceeds limit of 1 MiB");
    }
    auto tokens = compiler::Lexer(std::string(source), true, origin).Tokenize();
    return syntax_detail::DocumentParser(std::move(tokens), std::move(origin)).Parse();
}

SyntaxNode ParseSyntax(std::string_view source, SourceOrigin origin)
{
    auto document = ParseDocument(source, std::move(origin));
    if (document.imports.empty() && document.declarations.size() == 1) {
        if (auto *entry = std::get_if<SyntaxDocumentExport>(&document.declarations.front());
            entry && entry->exported && entry->models.empty()) {
            return std::move(entry->root);
        }
    }
    throw compiler::CompilerError(document.origin, document.span,
                                  "module declarations require document binding; expected one "
                                  "exported document without imports");
}
} // namespace prism::runtime
