#include "parser_p.hpp"

#include <string_view>

namespace prism::lumen {

namespace {

constexpr std::string_view kModelItemsFieldName = "items";

} // namespace

ModelDecl LumenParser::ParseModel(bool is_public, compiler::SourcePosition start)
{
    ModelDecl decl;
    decl.is_public = is_public;
    decl.name = Expect(TokenKind::Identifier, "Expected model name").text;
    Expect(TokenKind::OpenBrace, "Expected '{' to open model body");

    bool has_items = false;

    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        if (Match(TokenKind::Comma) || Match(TokenKind::Semicolon)) {
            continue;
        }

        if (CheckKeyword(Keyword::Query)) {
            decl.queries.push_back(ParseModelQuery());
            continue;
        }

        if (CheckKeyword(Keyword::Pager)) {
            decl.pagers.push_back(ParseModelPager());
            continue;
        }

        const Token &field_tok = Peek();
        if (field_tok.kind != TokenKind::Identifier || field_tok.text != kModelItemsFieldName) {
            ErrorAt(field_tok, "Expected 'items', 'query', or 'pager' inside model body");
        }
        if (has_items) {
            ErrorAt(field_tok, "Duplicate 'items' declaration inside model '" + decl.name + "'");
        }

        Advance();
        Expect(TokenKind::Colon, "Expected ':' after 'items'");
        decl.items_type = ParseTypeRef();
        if (!decl.items_type.is_list || !decl.items_type.element_type) {
            ErrorAt(Peek(), "Model 'items' field must have type 'list<Struct>'");
        }
        ExpectKeyword(Keyword::Key, "Model 'items' declaration requires 'key <field>'");
        decl.key_field = ExpectIdentifierOrKeywordName("Expected key field name after 'key'");
        Match(TokenKind::Comma);
        Match(TokenKind::Semicolon);
        has_items = true;
    }

    const Token &close = Expect(TokenKind::CloseBrace, "Expected '}' to close model body");
    if (!has_items) {
        ErrorAt(close, "Model '" + decl.name + "' requires an 'items: list<Struct> key <field>'");
    }

    decl.span = {origin_.id, start, close.span.end};
    return decl;
}

ModelQueryAst LumenParser::ParseModelQuery()
{
    const auto start = ExpectKeyword(Keyword::Query, "Expected 'query'").span.begin;
    ModelQueryAst query;
    query.name = ExpectIdentifierOrKeywordName("Expected query name");
    Expect(TokenKind::Equal, "Expected '=' after query name");
    query.source_name = ExpectIdentifierOrKeywordName("Expected query source name");

    if (MatchKeyword(Keyword::Where)) {
        query.where_expr = ParseExpr();
    }

    if (MatchKeyword(Keyword::Order)) {
        ExpectKeyword(Keyword::By, "Expected 'by' after 'order'");
        query.order_by_expr = ParseExpr();
        if (MatchKeyword(Keyword::Desc)) {
            query.order_desc = true;
        } else {
            MatchKeyword(Keyword::Asc);
        }
    }

    Match(TokenKind::Comma);
    Match(TokenKind::Semicolon);
    query.span = {origin_.id, start, Peek().span.begin};
    return query;
}

ModelPagerAst LumenParser::ParseModelPager()
{
    const auto start = ExpectKeyword(Keyword::Pager, "Expected 'pager'").span.begin;
    ModelPagerAst pager;
    pager.name = ExpectIdentifierOrKeywordName("Expected pager name");
    Expect(TokenKind::Equal, "Expected '=' after pager name");
    pager.source_name = ExpectIdentifierOrKeywordName("Expected pager source name");

    ExpectKeyword(Keyword::Page, "Expected 'page <expr>' in pager declaration");
    pager.page_expr = ParseExpr();

    ExpectKeyword(Keyword::Size, "Expected 'size <expr>' in pager declaration");
    pager.page_size_expr = ParseExpr();

    Match(TokenKind::Comma);
    Match(TokenKind::Semicolon);
    pager.span = {origin_.id, start, Peek().span.begin};
    return pager;
}

void LumenParser::ParseAppModels(std::vector<AppModelBindingAst> &out_models)
{
    Expect(TokenKind::OpenBrace, "Expected '{' after 'models'");
    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        const auto mstart = Peek().span.begin;
        AppModelBindingAst binding;
        binding.alias = ExpectIdentifierOrKeywordName("Expected model binding alias");
        Expect(TokenKind::Colon, "Expected ':' after model binding alias");

        const std::string first = Expect(TokenKind::Identifier, "Expected model reference").text;
        if (Match(TokenKind::Dot)) {
            binding.target_module = first;
            binding.model_name =
                Expect(TokenKind::Identifier, "Expected model name after '.'").text;
        } else {
            binding.model_name = first;
        }

        Match(TokenKind::Comma);
        Match(TokenKind::Semicolon);
        binding.span = {origin_.id, mstart, Peek().span.begin};
        out_models.push_back(std::move(binding));
    }
    Expect(TokenKind::CloseBrace, "Expected '}' after models block");
}

} // namespace prism::lumen
