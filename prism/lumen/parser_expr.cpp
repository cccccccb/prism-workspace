#include "parser_p.hpp"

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

ExprPtr LumenParser::ParsePrimary()
{
    const Token &tok = Peek();

    if (tok.kind == TokenKind::NumberLiteral) {
        const Token num = Advance();
        return MakeExpr(LiteralExpr{num.number_value, false}, num.span);
    }
    if (tok.kind == TokenKind::StringLiteral) {
        const Token str = Advance();
        return MakeExpr(LiteralExpr{str.text, false}, str.span);
    }
    if (tok.kind == TokenKind::StringInterpHead) {
        return ParseStringInterp();
    }
    if (tok.kind == TokenKind::ColorLiteral) {
        const Token color = Advance();
        return MakeExpr(LiteralExpr{color.color_rgba, true}, color.span);
    }
    if (tok.kind == TokenKind::ThemeToken) {
        const Token theme = Advance();
        return MakeExpr(ThemeTokenExpr{theme.text}, theme.span);
    }
    if (tok.kind == TokenKind::EnvToken) {
        const Token env = Advance();
        return MakeExpr(EnvExpr{env.env_source}, env.span);
    }
    if (tok.kind == TokenKind::EnumLiteral) {
        const Token en = Advance();
        return MakeExpr(EnumLiteralExpr{en.text}, en.span);
    }
    if (MatchKeyword(Keyword::True)) {
        return MakeExpr(LiteralExpr{true, false}, tok.span);
    }
    if (MatchKeyword(Keyword::False)) {
        return MakeExpr(LiteralExpr{false, false}, tok.span);
    }
    if (MatchKeyword(Keyword::Asset)) {
        Expect(TokenKind::OpenParen, "Expected '(' after 'asset'");
        const Token path = Expect(TokenKind::StringLiteral, "Expected asset path string");
        const Token close = Expect(TokenKind::CloseParen, "Expected ')' after asset path");
        return MakeExpr(AssetExpr{path.text}, {origin_.id, tok.span.begin, close.span.end});
    }
    if (Match(TokenKind::OpenParen)) {
        ExprPtr inner = ParseExpr();
        Expect(TokenKind::CloseParen, "Expected ')'");
        return inner;
    }
    if (Match(TokenKind::OpenBracket)) {
        std::vector<ExprPtr> elements;
        while (!Check(TokenKind::CloseBracket) && !Check(TokenKind::EndOfFile)) {
            elements.push_back(ParseExpr());
            if (!Match(TokenKind::Comma)) {
                break;
            }
        }
        const Token close = Expect(TokenKind::CloseBracket, "Expected ']'");
        return MakeExpr(ListLiteralExpr{std::move(elements)},
                        {origin_.id, tok.span.begin, close.span.end});
    }
    if (MatchKeyword(Keyword::State)) {
        return MakeExpr(BuiltinRootExpr{BuiltinRoot::State}, tok.span);
    }
    if (MatchKeyword(Keyword::Actions)) {
        return MakeExpr(BuiltinRootExpr{BuiltinRoot::Actions}, tok.span);
    }
    if (tok.kind == TokenKind::Identifier) {
        const Token ident = Advance();
        return MakeExpr(IdentExpr{ident.text}, ident.span);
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
