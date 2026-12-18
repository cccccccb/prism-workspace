#include "parser_p.hpp"

#include <array>
#include <utility>

namespace prism::lumen {

namespace {

static ExprPtr MakeExpr(auto data, compiler::SourceSpan span)
{
    auto expr = std::make_shared<Expr>();
    expr->data = std::move(data);
    expr->span = span;
    return expr;
}

} // namespace

ExprPtr LumenParser::ParseExpr()
{
    if (++expr_depth_ > ir::kMaxExprDepth) {
        ErrorAt(Peek(), "Expression nesting exceeds maximum depth");
    }

    ExprPtr result;
    if (MatchKeyword(Keyword::Set)) {
        result = ParseLocalMutation(ir::LocalMutationKind::Set);
    } else if (MatchKeyword(Keyword::Toggle)) {
        result = ParseLocalMutation(ir::LocalMutationKind::Toggle);
    } else {
        result = ParseTernary();
    }

    --expr_depth_;
    return result;
}

ExprPtr LumenParser::ParseLocalMutation(ir::LocalMutationKind kind)
{
    const auto start = Peek().span.begin;
    ExpectKeyword(Keyword::State, "Local state mutation must target 'state.<field>'");
    Expect(TokenKind::Dot, "Expected '.' after 'state'");

    LocalMutationExpr mutation;
    mutation.kind = kind;
    mutation.target_slot = ExpectIdentifierOrKeywordName("Expected state field name");

    if (kind == ir::LocalMutationKind::Set) {
        Expect(TokenKind::Equal, "Expected '=' in 'set state.<field> = <expr>'");
        mutation.value = ParseTernary();
    }

    return MakeExpr(std::move(mutation), {origin_.id, start, Peek().span.begin});
}

ExprPtr LumenParser::ParseTernary()
{
    ExprPtr condition = ParseOr();
    if (!Match(TokenKind::Question)) {
        return condition;
    }

    ExprPtr then_expr = ParseTernary();
    Expect(TokenKind::Colon, "Expected ':' in ternary expression");
    ExprPtr else_expr = ParseTernary();

    const compiler::SourceSpan span = {origin_.id, condition->span.begin, else_expr->span.end};
    return MakeExpr(TernaryExpr{std::move(condition), std::move(then_expr), std::move(else_expr)},
                    span);
}

ExprPtr LumenParser::ParseOr()
{
    ExprPtr lhs = ParseAnd();
    while (Match(TokenKind::OrOr)) {
        ExprPtr rhs = ParseAnd();
        const compiler::SourceSpan span = {origin_.id, lhs->span.begin, rhs->span.end};
        lhs = MakeExpr(BinaryExpr{BinaryOp::Or, std::move(lhs), std::move(rhs)}, span);
    }
    return lhs;
}

ExprPtr LumenParser::ParseAnd()
{
    ExprPtr lhs = ParseEquality();
    while (Match(TokenKind::AndAnd)) {
        ExprPtr rhs = ParseEquality();
        const compiler::SourceSpan span = {origin_.id, lhs->span.begin, rhs->span.end};
        lhs = MakeExpr(BinaryExpr{BinaryOp::And, std::move(lhs), std::move(rhs)}, span);
    }
    return lhs;
}

ExprPtr LumenParser::ParseEquality()
{
    ExprPtr lhs = ParseComparison();
    while (Check(TokenKind::EqualEqual) || Check(TokenKind::BangEqual)) {
        const BinaryOp op = Advance().kind == TokenKind::EqualEqual ? BinaryOp::Eq : BinaryOp::Ne;
        ExprPtr rhs = ParseComparison();
        const compiler::SourceSpan span = {origin_.id, lhs->span.begin, rhs->span.end};
        lhs = MakeExpr(BinaryExpr{op, std::move(lhs), std::move(rhs)}, span);
    }
    return lhs;
}

ExprPtr LumenParser::ParseComparison()
{
    ExprPtr lhs = ParseAdditive();
    while (Check(TokenKind::Less) || Check(TokenKind::LessEqual) || Check(TokenKind::Greater) ||
           Check(TokenKind::GreaterEqual)) {
        const TokenKind kind = Advance().kind;
        BinaryOp op = BinaryOp::Lt;
        if (kind == TokenKind::LessEqual) {
            op = BinaryOp::Le;
        } else if (kind == TokenKind::Greater) {
            op = BinaryOp::Gt;
        } else if (kind == TokenKind::GreaterEqual) {
            op = BinaryOp::Ge;
        }

        ExprPtr rhs = ParseAdditive();
        const compiler::SourceSpan span = {origin_.id, lhs->span.begin, rhs->span.end};
        lhs = MakeExpr(BinaryExpr{op, std::move(lhs), std::move(rhs)}, span);
    }
    return lhs;
}

ExprPtr LumenParser::ParseAdditive()
{
    ExprPtr lhs = ParseMultiplicative();
    while (Check(TokenKind::Plus) || Check(TokenKind::Minus)) {
        const BinaryOp op = Advance().kind == TokenKind::Plus ? BinaryOp::Add : BinaryOp::Sub;
        ExprPtr rhs = ParseMultiplicative();
        const compiler::SourceSpan span = {origin_.id, lhs->span.begin, rhs->span.end};
        lhs = MakeExpr(BinaryExpr{op, std::move(lhs), std::move(rhs)}, span);
    }
    return lhs;
}

ExprPtr LumenParser::ParseMultiplicative()
{
    ExprPtr lhs = ParseUnary();
    while (Check(TokenKind::Star) || Check(TokenKind::Slash)) {
        const BinaryOp op = Advance().kind == TokenKind::Star ? BinaryOp::Mul : BinaryOp::Div;
        ExprPtr rhs = ParseUnary();
        const compiler::SourceSpan span = {origin_.id, lhs->span.begin, rhs->span.end};
        lhs = MakeExpr(BinaryExpr{op, std::move(lhs), std::move(rhs)}, span);
    }
    return lhs;
}

ExprPtr LumenParser::ParseUnary()
{
    if (Check(TokenKind::Bang) || Check(TokenKind::Minus)) {
        const Token tok = Advance();
        const UnaryOp op = tok.kind == TokenKind::Bang ? UnaryOp::Not : UnaryOp::Neg;
        ExprPtr operand = ParseUnary();
        const compiler::SourceSpan span = {origin_.id, tok.span.begin, operand->span.end};
        return MakeExpr(UnaryExpr{op, std::move(operand)}, span);
    }
    return ParsePostfix();
}

ExprPtr LumenParser::ParsePostfix()
{
    ExprPtr expr = ParsePrimary();

    while (true) {
        if (Match(TokenKind::Dot)) {
            const std::string member =
                ExpectIdentifierOrKeywordName("Expected member name after '.'");
            const compiler::SourceSpan span = {origin_.id, expr->span.begin, Peek().span.begin};
            expr = MakeExpr(MemberExpr{std::move(expr), member}, span);
        } else if (Match(TokenKind::OpenParen)) {
            std::vector<ExprPtr> args;
            while (!Check(TokenKind::CloseParen) && !Check(TokenKind::EndOfFile)) {
                args.push_back(ParseExpr());
                if (!Match(TokenKind::Comma)) {
                    break;
                }
            }
            const Token close = Expect(TokenKind::CloseParen, "Expected ')' after call arguments");
            const compiler::SourceSpan span = {origin_.id, expr->span.begin, close.span.end};
            expr = MakeExpr(CallExpr{std::move(expr), std::move(args)}, span);
        } else {
            break;
        }
    }

    return expr;
}

ExprPtr LumenParser::ParseNumberPrimary()
{
    const Token num = Advance();
    return MakeExpr(LiteralExpr{num.number_value, false}, num.span);
}

ExprPtr LumenParser::ParseStringPrimary()
{
    const Token str = Advance();
    return MakeExpr(LiteralExpr{str.text, false}, str.span);
}

ExprPtr LumenParser::ParseColorPrimary()
{
    const Token color = Advance();
    return MakeExpr(LiteralExpr{color.color_rgba, true}, color.span);
}

ExprPtr LumenParser::ParseThemePrimary()
{
    const Token theme = Advance();
    return MakeExpr(ThemeTokenExpr{theme.text}, theme.span);
}

ExprPtr LumenParser::ParseEnvPrimary()
{
    const Token env = Advance();
    return MakeExpr(EnvExpr{env.env_source}, env.span);
}

ExprPtr LumenParser::ParseEnumPrimary()
{
    const Token en = Advance();
    return MakeExpr(EnumLiteralExpr{en.text}, en.span);
}

ExprPtr LumenParser::ParseParenPrimary()
{
    Advance(); // '('
    ExprPtr inner = ParseExpr();
    Expect(TokenKind::CloseParen, "Expected ')'");
    return inner;
}

ExprPtr LumenParser::ParseListPrimary()
{
    const Token open = Advance(); // '['
    std::vector<ExprPtr> elements;
    while (!Check(TokenKind::CloseBracket) && !Check(TokenKind::EndOfFile)) {
        elements.push_back(ParseExpr());
        if (!Match(TokenKind::Comma)) {
            break;
        }
    }

    const Token close = Expect(TokenKind::CloseBracket, "Expected ']'");
    return MakeExpr(ListLiteralExpr{std::move(elements)},
                    {origin_.id, open.span.begin, close.span.end});
}

ExprPtr LumenParser::ParseIdentPrimary()
{
    const Token ident = Advance();
    return MakeExpr(IdentExpr{ident.text}, ident.span);
}

ExprPtr LumenParser::ParseBoolPrimary()
{
    const Token tok = Advance();
    return MakeExpr(LiteralExpr{tok.keyword == Keyword::True, false}, tok.span);
}

ExprPtr LumenParser::ParseAssetPrimary()
{
    const Token tok = Advance();
    Expect(TokenKind::OpenParen, "Expected '(' after 'asset'");
    const Token path = Expect(TokenKind::StringLiteral, "Expected asset path string");
    const Token close = Expect(TokenKind::CloseParen, "Expected ')' after asset path");
    return MakeExpr(AssetExpr{path.text}, {origin_.id, tok.span.begin, close.span.end});
}

ExprPtr LumenParser::ParseBuiltinRootPrimary()
{
    const Token tok = Advance();
    const BuiltinRoot root =
        tok.keyword == Keyword::State ? BuiltinRoot::State : BuiltinRoot::Actions;
    return MakeExpr(BuiltinRootExpr{root}, tok.span);
}

ExprPtr LumenParser::ParsePrimary()
{
    using PrimaryHandler = ExprPtr (LumenParser::*)();

    static constexpr std::array<std::pair<TokenKind, PrimaryHandler>, 10> kTokenHandlers = {{
        {TokenKind::NumberLiteral, &LumenParser::ParseNumberPrimary},
        {TokenKind::StringLiteral, &LumenParser::ParseStringPrimary},
        {TokenKind::StringInterpHead, &LumenParser::ParseStringInterp},
        {TokenKind::ColorLiteral, &LumenParser::ParseColorPrimary},
        {TokenKind::ThemeToken, &LumenParser::ParseThemePrimary},
        {TokenKind::EnvToken, &LumenParser::ParseEnvPrimary},
        {TokenKind::EnumLiteral, &LumenParser::ParseEnumPrimary},
        {TokenKind::OpenParen, &LumenParser::ParseParenPrimary},
        {TokenKind::OpenBracket, &LumenParser::ParseListPrimary},
        {TokenKind::Identifier, &LumenParser::ParseIdentPrimary},
    }};

    static constexpr std::array<std::pair<Keyword, PrimaryHandler>, 5> kKeywordHandlers = {{
        {Keyword::True, &LumenParser::ParseBoolPrimary},
        {Keyword::False, &LumenParser::ParseBoolPrimary},
        {Keyword::Asset, &LumenParser::ParseAssetPrimary},
        {Keyword::State, &LumenParser::ParseBuiltinRootPrimary},
        {Keyword::Actions, &LumenParser::ParseBuiltinRootPrimary},
    }};

    const Token &tok = Peek();

    if (tok.kind == TokenKind::Keyword) {
        for (const auto &[kw, handler] : kKeywordHandlers) {
            if (tok.keyword == kw) {
                return (this->*handler)();
            }
        }
    }

    for (const auto &[kind, handler] : kTokenHandlers) {
        if (tok.kind == kind) {
            return (this->*handler)();
        }
    }

    ErrorAt(tok, "Expected expression, got '" + tok.text + "'");
}

ExprPtr LumenParser::ParseStringInterp()
{
    const Token head = Expect(TokenKind::StringInterpHead, "Expected interpolated string");
    StringInterpExpr interp;
    interp.literals.push_back(head.text);

    while (true) {
        interp.parts.push_back(ParseExpr());
        if (Check(TokenKind::StringInterpMid)) {
            interp.literals.push_back(Advance().text);
        } else if (Check(TokenKind::StringInterpTail)) {
            const Token tail = Advance();
            interp.literals.push_back(tail.text);
            return MakeExpr(std::move(interp), {origin_.id, head.span.begin, tail.span.end});
        } else {
            ErrorAt(Peek(), "Unterminated string interpolation");
        }
    }
}

} // namespace prism::lumen
