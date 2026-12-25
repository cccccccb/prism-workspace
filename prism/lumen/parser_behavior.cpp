#include "parser_p.hpp"

#include "prism/ui/reactive_schema.hpp"

#include <array>
#include <optional>
#include <string_view>
#include <utility>

namespace prism::lumen {

namespace {

enum class FollowOption : std::uint8_t {
    Ratio = 0,
    Damping = 1,
};

constexpr std::array<std::pair<std::string_view, FollowOption>, 2> kFollowOptions = {{
    {"ratio", FollowOption::Ratio},
    {"damping", FollowOption::Damping},
}};

std::optional<FollowOption> FindFollowOption(std::string_view key) noexcept
{
    for (const auto &[label, opt] : kFollowOptions) {
        if (label == key) {
            return opt;
        }
    }
    return std::nullopt;
}

} // namespace

BehaviorDecl LumenParser::ParseBehavior(bool is_public, compiler::SourcePosition start)
{
    BehaviorDecl decl;
    decl.is_public = is_public;
    decl.name = Expect(TokenKind::Identifier, "Expected behavior name").text;

    if (Check(TokenKind::OpenParen)) {
        decl.params = ParseParamList();
    }

    if (MatchKeyword(Keyword::On)) {
        while (true) {
            decl.target_kinds.push_back(
                Expect(TokenKind::Identifier, "Expected target control kind after 'on'").text);
            if (!Match(TokenKind::Pipe)) {
                break;
            }
        }
    }

    Expect(TokenKind::OpenBrace, "Expected '{' to open behavior body");
    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        if (Match(TokenKind::Semicolon) || Match(TokenKind::Comma)) {
            continue;
        }
        if (CheckKeyword(Keyword::Hysteresis)) {
            decl.hysteresis = ParseBehaviorHysteresis();
        } else if (CheckKeyword(Keyword::Channel)) {
            decl.channels.push_back(ParseBehaviorChannel());
        } else if (CheckKeyword(Keyword::Let)) {
            decl.lets.push_back(ParseBehaviorLet());
        } else if (CheckKeyword(Keyword::For)) {
            decl.child_blocks.push_back(ParseBehaviorChildBlock());
        } else if (CheckKeyword(Keyword::Watch)) {
            decl.watches.push_back(ParseWatch());
        } else {
            decl.assigns.push_back(ParseBehaviorAssign());
        }
    }

    Expect(TokenKind::CloseBrace, "Expected '}' to close behavior body");
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

AttachAst LumenParser::ParseAttach()
{
    const auto start = ExpectKeyword(Keyword::Attach, "Expected 'attach'").span.begin;
    AttachAst out;
    out.behavior_name = Expect(TokenKind::Identifier, "Expected behavior name after 'attach'").text;
    if (Match(TokenKind::OpenParen)) {
        out.args = ParsePropArgs(TokenKind::CloseParen);
        Expect(TokenKind::CloseParen, "Expected ')' after attach arguments");
    }
    Match(TokenKind::Semicolon);
    out.span = {origin_.id, start, Peek().span.begin};
    return out;
}

WatchAst LumenParser::ParseWatch()
{
    const auto start = ExpectKeyword(Keyword::Watch, "Expected 'watch'").span.begin;
    WatchAst out;
    out.condition = ParseExpr();
    Expect(TokenKind::Arrow, "Expected '->' after watch condition");
    out.action = ParseExpr();
    Match(TokenKind::Semicolon);
    out.span = {origin_.id, start, Peek().span.begin};
    return out;
}

BehaviorHysteresisAst LumenParser::ParseBehaviorHysteresis()
{
    const auto start = ExpectKeyword(Keyword::Hysteresis, "Expected 'hysteresis'").span.begin;
    BehaviorHysteresisAst out;
    Expect(TokenKind::OpenBrace, "Expected '{' after 'hysteresis'");
    out.properties = ParsePropArgs(TokenKind::CloseBrace);
    Expect(TokenKind::CloseBrace, "Expected '}' after hysteresis properties");
    out.span = {origin_.id, start, Peek().span.begin};
    return out;
}

BehaviorChannelAst LumenParser::ParseBehaviorChannel()
{
    const auto start = ExpectKeyword(Keyword::Channel, "Expected 'channel'").span.begin;
    BehaviorChannelAst ch;
    ch.name = ExpectIdentifierOrKeywordName("Expected channel name");
    if (Match(TokenKind::Colon)) {
        (void)ParseTypeRef();
    }
    Expect(TokenKind::Equal, "Expected '=' after channel name");
    ch.target_expr = ParseExpr();

    ExpectKeyword(Keyword::Using, "Channel declaration requires 'using <motion>'");
    if (MatchKeyword(Keyword::Follow)) {
        ch.is_follow = true;
        Expect(TokenKind::OpenParen, "Expected '(' after 'follow'");
        ch.motion_expr = ParseExpr();
        while (Match(TokenKind::Comma)) {
            if (Check(TokenKind::CloseParen)) {
                break;
            }
            const std::string key =
                ExpectIdentifierOrKeywordName("Expected follow option name ('ratio' or 'damping')");
            Expect(TokenKind::Colon, "Expected ':' after follow option name");
            ExprPtr val = ParseExpr();
            const auto opt = FindFollowOption(key);
            if (!opt) {
                ErrorAt(Peek(), "Unknown follow option '" + key + "'");
            }
            if (*opt == FollowOption::Ratio) {
                ch.follow_ratio_expr = std::move(val);
            } else {
                ch.follow_damping_expr = std::move(val);
            }
        }
        Expect(TokenKind::CloseParen, "Expected ')' after follow(...)");
    } else {
        ch.motion_expr = ParseExpr();
    }

    if (MatchKeyword(Keyword::SnapOnEnter)) {
        Expect(TokenKind::Colon, "Expected ':' after 'snapOnEnter'");
        ch.snap_on_enter_expr = ParseExpr();
    }

    Match(TokenKind::Semicolon);
    ch.span = {origin_.id, start, Peek().span.begin};
    return ch;
}

BehaviorLetAst LumenParser::ParseBehaviorLet()
{
    const auto start = ExpectKeyword(Keyword::Let, "Expected 'let'").span.begin;
    BehaviorLetAst out;
    out.name = ExpectIdentifierOrKeywordName("Expected local variable name after 'let'");
    Expect(TokenKind::Equal, "Expected '=' after 'let' variable name");
    out.value = ParseExpr();
    Match(TokenKind::Semicolon);
    out.span = {origin_.id, start, Peek().span.begin};
    return out;
}

BehaviorAssignAst LumenParser::ParseBehaviorAssign()
{
    const auto start = Peek().span.begin;
    BehaviorAssignAst out;
    out.target_var = ExpectIdentifierOrKeywordName("Expected assignment target ('self' or child)");
    Expect(TokenKind::Dot, "Expected '.' after assignment target");
    out.property = ExpectIdentifierOrKeywordName("Expected target property name");
    Expect(TokenKind::Equal, "Expected '=' in behavior property assignment");
    out.value = ParseExpr();
    Match(TokenKind::Semicolon);
    out.span = {origin_.id, start, Peek().span.begin};
    return out;
}

BehaviorChildBlockAst LumenParser::ParseBehaviorChildBlock()
{
    const auto start = ExpectKeyword(Keyword::For, "Expected 'for'").span.begin;
    BehaviorChildBlockAst block;
    block.child_var = ExpectIdentifierOrKeywordName("Expected child variable name after 'for'");
    ExpectKeyword(Keyword::In, "Expected 'in' after child variable");
    ExpectKeyword(Keyword::Self, "Expected 'self.children' in behavior child loop");
    Expect(TokenKind::Dot, "Expected '.' after 'self'");
    const Token children_tok = Expect(TokenKind::Identifier, "Expected 'children' after 'self.'");
    if (children_tok.text != ui::kChildrenPropName) {
        ErrorAt(children_tok, "Behavior 'for' loop must iterate over 'self.children'");
    }
    if (MatchKeyword(Keyword::Where)) {
        block.where_expr = ParseExpr();
    }

    Expect(TokenKind::OpenBrace, "Expected '{' to open behavior child block");
    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        if (Match(TokenKind::Semicolon) || Match(TokenKind::Comma)) {
            continue;
        }
        if (CheckKeyword(Keyword::Let)) {
            block.lets.push_back(ParseBehaviorLet());
        } else {
            block.assigns.push_back(ParseBehaviorAssign());
        }
    }
    Expect(TokenKind::CloseBrace, "Expected '}' to close behavior child block");
    block.span = {origin_.id, start, Peek().span.begin};
    return block;
}

} // namespace prism::lumen
