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
    while (Check(TokenKind::Star) || Check(TokenKind::Slash) || Check(TokenKind::Percent)) {
        const TokenKind kind = Advance().kind;
        const BinaryOp op = kind == TokenKind::Star    ? BinaryOp::Mul
                            : kind == TokenKind::Slash ? BinaryOp::Div
                                                       : BinaryOp::Mod;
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

ExprPtr LumenParser::ParseGradientPrimary(const Token &fn_tok)
{
    Expect(TokenKind::OpenParen, "Expected '(' after gradient function");
    std::string spec = fn_tok.text + "(";
    bool uses_theme_token = false;
    bool need_space = false;
    bool prev_number = false;
    bool prev_minus = false;

    while (!Check(TokenKind::CloseParen) && !Check(TokenKind::EndOfFile)) {
        const Token tok = Advance();
        if (tok.kind == TokenKind::Comma) {
            spec += ", ";
            need_space = false;
            prev_number = false;
            prev_minus = false;
            continue;
        }
        if (tok.kind == TokenKind::Percent) {
            if (!prev_number) {
                ErrorAt(tok, "'%' in gradient must immediately follow a number");
            }
            spec.push_back('%');
            need_space = true;
            prev_number = false;
            prev_minus = false;
            continue;
        }
        if (tok.kind == TokenKind::Identifier && tok.text == "deg") {
            if (!prev_number) {
                ErrorAt(tok, "'deg' in gradient must immediately follow a number");
            }
            spec += "deg";
            need_space = true;
            prev_number = false;
            prev_minus = false;
            continue;
        }
        if (tok.kind == TokenKind::Minus) {
            if (need_space) {
                spec.push_back(' ');
            }
            spec.push_back('-');
            need_space = false;
            prev_number = false;
            prev_minus = true;
            continue;
        }
        if (tok.kind == TokenKind::NumberLiteral) {
            if (need_space && !prev_minus) {
                spec.push_back(' ');
            }
            spec += tok.text;
            need_space = true;
            prev_number = true;
            prev_minus = false;
            continue;
        }
        if (tok.kind == TokenKind::ColorLiteral) {
            if (need_space) {
                spec.push_back(' ');
            }
            spec += tok.text;
            need_space = true;
            prev_number = false;
            prev_minus = false;
            continue;
        }
        if (tok.kind == TokenKind::ThemeToken) {
            if (need_space) {
                spec.push_back(' ');
            }
            spec.push_back('@');
            spec += tok.text;
            uses_theme_token = true;
            need_space = true;
            prev_number = false;
            prev_minus = false;
            continue;
        }
        ErrorAt(tok, "Unexpected token '" + tok.text + "' inside " + fn_tok.text + "(...)");
    }

    const Token close = Expect(TokenKind::CloseParen, "Expected ')' after gradient arguments");
    spec.push_back(')');
    return MakeExpr(GradientExpr{std::move(spec), uses_theme_token},
                    {origin_.id, fn_tok.span.begin, close.span.end});
}

ExprPtr LumenParser::ParseIdentPrimary()
{
    const Token ident = Advance();
    if ((ident.text == "linear" || ident.text == "radial" || ident.text == "sweep") &&
        Check(TokenKind::OpenParen)) {
        return ParseGradientPrimary(ident);
    }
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
    BuiltinRoot root = BuiltinRoot::State;
    if (tok.keyword == Keyword::Actions) {
        root = BuiltinRoot::Actions;
    } else if (tok.keyword == Keyword::Models) {
        root = BuiltinRoot::Models;
    }
    return MakeExpr(BuiltinRootExpr{root}, tok.span);
}

ExprPtr LumenParser::ParsePrimary()
{
    using PrimaryHandler = ExprPtr (LumenParser::*)();

    static constexpr std::array<std::pair<TokenKind, PrimaryHandler>, 9> kTokenHandlers = {{
        {TokenKind::NumberLiteral, &LumenParser::ParseNumberPrimary},
        {TokenKind::StringLiteral, &LumenParser::ParseStringPrimary},
        {TokenKind::StringInterpHead, &LumenParser::ParseStringInterp},
        {TokenKind::ColorLiteral, &LumenParser::ParseColorPrimary},
        {TokenKind::ThemeToken, &LumenParser::ParseThemePrimary},
        {TokenKind::EnumLiteral, &LumenParser::ParseEnumPrimary},
        {TokenKind::OpenParen, &LumenParser::ParseParenPrimary},
        {TokenKind::OpenBracket, &LumenParser::ParseListPrimary},
        {TokenKind::Identifier, &LumenParser::ParseIdentPrimary},
    }};

    static constexpr std::array<std::pair<Keyword, PrimaryHandler>, 27> kKeywordHandlers = {{
        {Keyword::True, &LumenParser::ParseBoolPrimary},
        {Keyword::False, &LumenParser::ParseBoolPrimary},
        {Keyword::Asset, &LumenParser::ParseAssetPrimary},
        {Keyword::State, &LumenParser::ParseBuiltinRootPrimary},
        {Keyword::Actions, &LumenParser::ParseBuiltinRootPrimary},
        {Keyword::Models, &LumenParser::ParseBuiltinRootPrimary},
        {Keyword::Self, &LumenParser::ParseIdentPrimary},
        {Keyword::Parent, &LumenParser::ParseIdentPrimary},
        {Keyword::Child, &LumenParser::ParseIdentPrimary},
        {Keyword::Ref, &LumenParser::ParseIdentPrimary},
        {Keyword::Motion, &LumenParser::ParseIdentPrimary},
        {Keyword::Index, &LumenParser::ParseIdentPrimary},
        {Keyword::Count, &LumenParser::ParseIdentPrimary},
        {Keyword::Key, &LumenParser::ParseIdentPrimary},
        {Keyword::SharedKey, &LumenParser::ParseIdentPrimary},
        {Keyword::Theme, &LumenParser::ParseIdentPrimary},
        {Keyword::Enter, &LumenParser::ParseIdentPrimary},
        {Keyword::Exit, &LumenParser::ParseIdentPrimary},
        {Keyword::Model, &LumenParser::ParseIdentPrimary},
        {Keyword::Query, &LumenParser::ParseIdentPrimary},
        {Keyword::Pager, &LumenParser::ParseIdentPrimary},
        {Keyword::Order, &LumenParser::ParseIdentPrimary},
        {Keyword::By, &LumenParser::ParseIdentPrimary},
        {Keyword::Asc, &LumenParser::ParseIdentPrimary},
        {Keyword::Desc, &LumenParser::ParseIdentPrimary},
        {Keyword::Page, &LumenParser::ParseIdentPrimary},
        {Keyword::Size, &LumenParser::ParseIdentPrimary},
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
