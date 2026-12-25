#include "parser_p.hpp"

#include "catalog_p.hpp"

#include "prism/compiler/error.hpp"

namespace prism::lumen {

LumenParser::LumenParser(std::vector<Token> tokens, compiler::SourceOrigin origin)
    : tokens_(std::move(tokens)), origin_(std::move(origin))
{
}

const Token &LumenParser::Peek(std::size_t lookahead) const noexcept
{
    const std::size_t idx = cursor_ + lookahead;
    return idx < tokens_.size() ? tokens_[idx] : tokens_.back();
}

const Token &LumenParser::Advance() noexcept
{
    const Token &current = Peek();
    if (cursor_ + 1 < tokens_.size()) {
        ++cursor_;
    }
    return current;
}

bool LumenParser::Check(TokenKind kind) const noexcept
{
    return Peek().kind == kind;
}

bool LumenParser::CheckKeyword(Keyword kw) const noexcept
{
    return Peek().kind == TokenKind::Keyword && Peek().keyword == kw;
}

bool LumenParser::Match(TokenKind kind) noexcept
{
    if (!Check(kind)) {
        return false;
    }
    Advance();
    return true;
}

bool LumenParser::MatchKeyword(Keyword kw) noexcept
{
    if (!CheckKeyword(kw)) {
        return false;
    }
    Advance();
    return true;
}

const Token &LumenParser::Expect(TokenKind kind, std::string_view message)
{
    if (!Check(kind)) {
        ErrorAt(Peek(), std::string(message));
    }
    return Advance();
}

const Token &LumenParser::ExpectKeyword(Keyword kw, std::string_view message)
{
    if (!CheckKeyword(kw)) {
        ErrorAt(Peek(), std::string(message));
    }
    return Advance();
}

std::string LumenParser::ExpectIdentifierOrKeywordName(std::string_view message)
{
    if (Check(TokenKind::Identifier) || Check(TokenKind::Keyword)) {
        return Advance().text;
    }
    ErrorAt(Peek(), std::string(message));
}

std::string LumenParser::ExpectBindableName(std::string_view message)
{
    if (Check(TokenKind::Identifier)) {
        return Advance().text;
    }
    if (Check(TokenKind::Keyword)) {
        switch (Peek().keyword) {
        case Keyword::Model:
        case Keyword::Query:
        case Keyword::Pager:
        case Keyword::Order:
        case Keyword::By:
        case Keyword::Asc:
        case Keyword::Desc:
        case Keyword::Page:
        case Keyword::Size:
        case Keyword::Index:
        case Keyword::Count:
        case Keyword::Key:
        case Keyword::SharedKey:
        case Keyword::Theme:
        case Keyword::Motion:
        case Keyword::Enter:
        case Keyword::Exit:
            return Advance().text;
        default:
            break;
        }
    }
    ErrorAt(Peek(), std::string(message));
}

void LumenParser::ErrorAt(const Token &token, std::string message) const
{
    throw compiler::CompilerError(origin_, token.span, std::move(message));
}

ModuleAst LumenParser::ParseModule()
{
    ModuleAst module;
    module.origin = origin_;

    while (!Check(TokenKind::EndOfFile)) {
        if (Match(TokenKind::Semicolon)) {
            continue;
        }
        if (CheckKeyword(Keyword::Use)) {
            module.uses.push_back(ParseUse());
            continue;
        }

        const auto start = Peek().span.begin;
        const bool is_public = MatchKeyword(Keyword::Pub);

        if (MatchKeyword(Keyword::Struct)) {
            module.declarations.emplace_back(ParseStruct(is_public, start));
        } else if (MatchKeyword(Keyword::Const)) {
            module.declarations.emplace_back(ParseConst(is_public, start));
        } else if (MatchKeyword(Keyword::Preset)) {
            module.declarations.emplace_back(ParsePreset(is_public, start));
        } else if (MatchKeyword(Keyword::Component)) {
            module.declarations.emplace_back(ParseComponent(is_public, start));
        } else if (MatchKeyword(Keyword::View)) {
            module.declarations.emplace_back(ParseView(is_public, start));
        } else if (MatchKeyword(Keyword::Behavior)) {
            module.declarations.emplace_back(ParseBehavior(is_public, start));
        } else if (MatchKeyword(Keyword::Model)) {
            module.declarations.emplace_back(ParseModel(is_public, start));
        } else if (MatchKeyword(Keyword::App)) {
            if (is_public) {
                ErrorAt(Peek(), "'app' declaration does not take 'pub'");
            }
            module.declarations.emplace_back(ParseApp(start));
        } else if (MatchKeyword(Keyword::Preview)) {
            if (is_public) {
                ErrorAt(Peek(), "'preview' declaration does not take 'pub'");
            }
            module.declarations.emplace_back(ParsePreview(start));
        } else {
            ErrorAt(Peek(), "Unexpected top-level token: '" + Peek().text + "'");
        }
    }

    return module;
}

UseDecl LumenParser::ParseUse()
{
    const auto start = ExpectKeyword(Keyword::Use, "Expected 'use'").span.begin;

    UseDecl decl;
    decl.target = ParseUsePath();

    if (MatchKeyword(Keyword::As)) {
        decl.alias = Expect(TokenKind::Identifier, "Expected alias identifier after 'as'").text;
    } else if (Match(TokenKind::OpenBrace)) {
        while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
            decl.imported_names.push_back(
                Expect(TokenKind::Identifier, "Expected symbol name in import list").text);
            if (!Match(TokenKind::Comma)) {
                break;
            }
        }
        Expect(TokenKind::CloseBrace, "Expected '}' after import list");
    } else {
        ErrorAt(Peek(), "Expected 'as <Alias>' or '{ ... }' after 'use' path");
    }

    Match(TokenKind::Semicolon);
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

std::string LumenParser::ParseUsePath()
{
    if (Check(TokenKind::StringLiteral)) {
        return Advance().text;
    }

    std::string path;
    while (!Check(TokenKind::EndOfFile) && !CheckKeyword(Keyword::As) &&
           !Check(TokenKind::OpenBrace) && !Check(TokenKind::Semicolon)) {
        const Token &tok = Peek();
        if (tok.kind == TokenKind::Dot || tok.kind == TokenKind::Slash ||
            tok.kind == TokenKind::Minus || tok.kind == TokenKind::ColonColon ||
            tok.kind == TokenKind::Identifier || tok.kind == TokenKind::Keyword) {
            path += Advance().text;
        } else if (tok.kind == TokenKind::EnumLiteral) {
            path.push_back('.');
            path += Advance().text;
        } else {
            break;
        }
    }

    if (path.empty()) {
        ErrorAt(Peek(), "Expected module path after 'use'");
    }
    return path;
}

TypeRef LumenParser::ParseTypeRef()
{
    const auto start = Peek().span.begin;
    TypeRef ref;

    if (MatchKeyword(Keyword::List)) {
        ref.name = "list";
        ref.is_list = true;
        Expect(TokenKind::Less, "Expected '<' after 'list'");
        ref.element_type = ExpectIdentifierOrKeywordName("Expected list element type");
        Expect(TokenKind::Greater, "Expected '>' after list element type");
    } else {
        ref.name = ExpectIdentifierOrKeywordName("Expected type name");
    }

    ref.span = {origin_.id, start, Peek().span.begin};
    return ref;
}

std::vector<ParamAst> LumenParser::ParseParamList()
{
    std::vector<ParamAst> params;
    Expect(TokenKind::OpenParen, "Expected '('");

    while (!Check(TokenKind::CloseParen) && !Check(TokenKind::EndOfFile)) {
        const auto start = Peek().span.begin;
        ParamAst param;
        param.name = ExpectIdentifierOrKeywordName("Expected parameter name");
        Expect(TokenKind::Colon, "Expected ':' after parameter name");
        param.type = ParseTypeRef();
        if (Match(TokenKind::Equal)) {
            param.default_value = ParseExpr();
        }
        param.span = {origin_.id, start, Peek().span.begin};
        params.push_back(std::move(param));

        if (!Match(TokenKind::Comma)) {
            break;
        }
    }

    Expect(TokenKind::CloseParen, "Expected ')'");
    return params;
}

StructDecl LumenParser::ParseStruct(bool is_public, compiler::SourcePosition start)
{
    StructDecl decl;
    decl.is_public = is_public;
    decl.name = Expect(TokenKind::Identifier, "Expected struct name").text;
    Expect(TokenKind::OpenBrace, "Expected '{' after struct name");

    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        const auto field_start = Peek().span.begin;
        StructFieldAst field;
        field.name = ExpectIdentifierOrKeywordName("Expected struct field name");
        Expect(TokenKind::Colon, "Expected ':' after struct field name");
        field.type = ParseTypeRef();
        Match(TokenKind::Comma);
        Match(TokenKind::Semicolon);
        field.span = {origin_.id, field_start, Peek().span.begin};
        decl.fields.push_back(std::move(field));
    }

    Expect(TokenKind::CloseBrace, "Expected '}' after struct fields");
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

ConstDecl LumenParser::ParseConst(bool is_public, compiler::SourcePosition start)
{
    ConstDecl decl;
    decl.is_public = is_public;
    decl.name = Expect(TokenKind::Identifier, "Expected constant name").text;
    Expect(TokenKind::Colon, "Expected ':' after constant name");
    decl.type = ParseTypeRef();
    Expect(TokenKind::Equal, "Expected '=' in constant declaration");
    decl.value = ParseExpr();
    Match(TokenKind::Semicolon);
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

PresetDecl LumenParser::ParsePreset(bool is_public, compiler::SourcePosition start)
{
    PresetDecl decl;
    decl.is_public = is_public;
    decl.name = Expect(TokenKind::Identifier, "Expected preset name").text;
    if (MatchKeyword(Keyword::Use)) {
        decl.base_preset = Expect(TokenKind::Identifier, "Expected base preset name").text;
    }

    Expect(TokenKind::OpenBrace, "Expected '{' to open preset body");
    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        if (Match(TokenKind::Comma) || Match(TokenKind::Semicolon)) {
            continue;
        }
        if (CheckKeyword(Keyword::On)) {
            decl.states.push_back(ParseStateRule());
        } else if (CheckKeyword(Keyword::Motion)) {
            decl.motions.push_back(ParseMotionRule());
        } else if (CheckKeyword(Keyword::FocusRing)) {
            decl.focus_ring = ParseFocusRing();
        } else if (CheckKeyword(Keyword::Enter)) {
            decl.enter_pose = ParseLifecyclePose(Keyword::Enter);
        } else if (CheckKeyword(Keyword::Exit)) {
            decl.exit_pose = ParseLifecyclePose(Keyword::Exit);
        } else {
            const auto prop_start = Peek().span.begin;
            PropArg prop;
            prop.name = ParsePropKeyName();
            Expect(TokenKind::Colon, "Expected ':' after preset property");
            prop.value = ParseExpr();
            prop.span = {origin_.id, prop_start, Peek().span.begin};
            decl.properties.push_back(std::move(prop));
        }
    }

    Expect(TokenKind::CloseBrace, "Expected '}' to close preset body");
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

MotionRule LumenParser::ParseMotionRule()
{
    const auto start = ExpectKeyword(Keyword::Motion, "Expected 'motion'").span.begin;
    MotionRule rule;

    if (Match(TokenKind::OpenParen)) {
        while (!Check(TokenKind::CloseParen) && !Check(TokenKind::EndOfFile)) {
            rule.properties.push_back(
                ExpectIdentifierOrKeywordName("Expected property name in motion list"));
            if (!Match(TokenKind::Comma)) {
                break;
            }
        }
        Expect(TokenKind::CloseParen, "Expected ')' after motion property list");
    } else {
        rule.properties.push_back(ExpectIdentifierOrKeywordName("Expected property name"));
    }

    Expect(TokenKind::Colon, "Expected ':' after motion property list");
    rule.motion_name = Expect(TokenKind::StringLiteral, "Expected motion name string").text;
    rule.span = {origin_.id, start, Peek().span.begin};
    return rule;
}

StateRuleAst LumenParser::ParseStateRule()
{
    const auto start = ExpectKeyword(Keyword::On, "Expected 'on'").span.begin;
    StateRuleAst rule;
    rule.trigger = ExpectIdentifierOrKeywordName("Expected interaction state name");
    Expect(TokenKind::OpenBrace, "Expected '{' after state name");
    rule.properties = ParsePropArgs(TokenKind::CloseBrace);
    Expect(TokenKind::CloseBrace, "Expected '}' after state properties");
    rule.span = {origin_.id, start, Peek().span.begin};
    return rule;
}

FocusRingAst LumenParser::ParseFocusRing()
{
    const auto start = ExpectKeyword(Keyword::FocusRing, "Expected 'focusRing'").span.begin;
    FocusRingAst ring;
    Expect(TokenKind::OpenBrace, "Expected '{' after 'focusRing'");
    ring.properties = ParsePropArgs(TokenKind::CloseBrace);
    Expect(TokenKind::CloseBrace, "Expected '}' after focusRing properties");
    ring.span = {origin_.id, start, Peek().span.begin};
    return ring;
}

LifecyclePoseAst LumenParser::ParseLifecyclePose(Keyword keyword)
{
    const auto start =
        ExpectKeyword(keyword, keyword == Keyword::Enter ? "Expected 'enter'" : "Expected 'exit'")
            .span.begin;
    LifecyclePoseAst pose;
    Expect(TokenKind::OpenBrace, "Expected '{' after lifecycle pose keyword");
    pose.properties = ParsePropArgs(TokenKind::CloseBrace);
    Expect(TokenKind::CloseBrace, "Expected '}' after lifecycle pose properties");
    pose.span = {origin_.id, start, Peek().span.begin};
    return pose;
}

ComponentDecl LumenParser::ParseComponent(bool is_public, compiler::SourcePosition start)
{
    ComponentDecl decl;
    decl.is_public = is_public;
    decl.name = Expect(TokenKind::Identifier, "Expected component name").text;
    if (Check(TokenKind::OpenParen)) {
        decl.params = ParseParamList();
    }

    Expect(TokenKind::OpenBrace, "Expected '{' for component body");
    decl.root = ParseUiNode();
    Expect(TokenKind::CloseBrace, "Expected '}' after component root node");
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

ViewDecl LumenParser::ParseView(bool is_public, compiler::SourcePosition start)
{
    ViewDecl decl;
    decl.is_public = is_public;
    decl.name = Expect(TokenKind::Identifier, "Expected view name").text;

    Expect(TokenKind::OpenBrace, "Expected '{' for view body");
    decl.root = ParseUiNode();
    Expect(TokenKind::CloseBrace, "Expected '}' after view root node");
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

AppDecl LumenParser::ParseApp(compiler::SourcePosition start)
{
    AppDecl decl;
    decl.name = Expect(TokenKind::Identifier, "Expected app name").text;
    Expect(TokenKind::OpenBrace, "Expected '{' after app name");

    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        if (MatchKeyword(Keyword::Models)) {
            ParseAppModels(decl.models);
        } else if (MatchKeyword(Keyword::State)) {
            Expect(TokenKind::OpenBrace, "Expected '{' after 'state'");
            while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
                const auto fstart = Peek().span.begin;
                StateFieldAst field;
                field.is_local = MatchKeyword(Keyword::Local);
                field.name = ExpectIdentifierOrKeywordName("Expected state field name");
                Expect(TokenKind::Colon, "Expected ':' after state field name");
                field.type = ParseTypeRef();
                if (Match(TokenKind::Equal)) {
                    field.initial_value = ParseExpr();
                }
                Match(TokenKind::Comma);
                Match(TokenKind::Semicolon);
                field.span = {origin_.id, fstart, Peek().span.begin};
                decl.state_fields.push_back(std::move(field));
            }
            Expect(TokenKind::CloseBrace, "Expected '}' after state block");
        } else if (MatchKeyword(Keyword::Actions)) {
            Expect(TokenKind::OpenBrace, "Expected '{' after 'actions'");
            while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
                const auto astart = Peek().span.begin;
                ActionDeclAst action;
                action.name = ExpectIdentifierOrKeywordName("Expected action name");
                if (Check(TokenKind::OpenParen)) {
                    action.params = ParseParamList();
                }
                Match(TokenKind::Comma);
                Match(TokenKind::Semicolon);
                action.span = {origin_.id, astart, Peek().span.begin};
                decl.actions.push_back(std::move(action));
            }
            Expect(TokenKind::CloseBrace, "Expected '}' after actions block");
        } else if (MatchKeyword(Keyword::Regions)) {
            Expect(TokenKind::OpenBrace, "Expected '{' after 'regions'");
            while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
                const auto rstart = Peek().span.begin;
                RegionDeclAst region;
                region.name = ExpectIdentifierOrKeywordName("Expected region name");
                Expect(TokenKind::Colon, "Expected ':' after region name");
                const std::string first =
                    Expect(TokenKind::Identifier, "Expected region view reference").text;
                if (Match(TokenKind::Dot)) {
                    region.target_module = first;
                    region.target_view =
                        Expect(TokenKind::Identifier, "Expected view name after '.'").text;
                } else {
                    region.target_view = first;
                }
                if (Check(TokenKind::ThemeToken)) {
                    const Token phase_tok = Advance();
                    const auto phase = FindRegionPhase(phase_tok.text);
                    if (!phase) {
                        ErrorAt(phase_tok, "Unknown region phase '@" + phase_tok.text + "'");
                    }
                    region.phase = *phase;
                }
                Match(TokenKind::Comma);
                Match(TokenKind::Semicolon);
                region.span = {origin_.id, rstart, Peek().span.begin};
                decl.regions.push_back(std::move(region));
            }
            Expect(TokenKind::CloseBrace, "Expected '}' after regions block");
        } else if (MatchKeyword(Keyword::Layout)) {
            Expect(TokenKind::OpenBrace, "Expected '{' after 'layout'");
            decl.layout_root = ParseUiNode();
            Expect(TokenKind::CloseBrace, "Expected '}' after layout block");
        } else {
            ErrorAt(Peek(), "Unexpected token inside app block: '" + Peek().text + "'");
        }
    }

    Expect(TokenKind::CloseBrace, "Expected '}' to close app block");
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

PreviewDecl LumenParser::ParsePreview(compiler::SourcePosition start)
{
    PreviewDecl decl;
    decl.name = Expect(TokenKind::Identifier, "Expected preview name").text;
    Expect(TokenKind::OpenBrace, "Expected '{' after preview name");
    decl.root = ParseUiNode();
    Expect(TokenKind::CloseBrace, "Expected '}' after preview body");
    decl.span = {origin_.id, start, Peek().span.begin};
    return decl;
}

std::string LumenParser::ParsePropKeyName()
{
    std::string key = ExpectIdentifierOrKeywordName("Expected property name");
    if (Match(TokenKind::Dot)) {
        key.push_back('.');
        key += ExpectIdentifierOrKeywordName("Expected sub-property name after '.'");
    }
    return key;
}

std::vector<PropArg> LumenParser::ParsePropArgs(TokenKind closing_token)
{
    std::vector<PropArg> args;

    while (!Check(closing_token) && !Check(TokenKind::EndOfFile)) {
        const auto start = Peek().span.begin;
        PropArg arg;

        const bool named_simple = (Check(TokenKind::Identifier) || Check(TokenKind::Keyword)) &&
                                  Peek(1).kind == TokenKind::Colon;
        const bool named_dotted =
            (Check(TokenKind::Identifier) || Check(TokenKind::Keyword)) &&
            Peek(1).kind == TokenKind::Dot &&
            (Peek(2).kind == TokenKind::Identifier || Peek(2).kind == TokenKind::Keyword) &&
            Peek(3).kind == TokenKind::Colon;

        if (named_simple || named_dotted) {
            if (named_simple && CheckKeyword(Keyword::Preset)) {
                arg.special = SpecialArgKind::Preset;
            } else if (named_simple && CheckKeyword(Keyword::Key)) {
                arg.special = SpecialArgKind::Key;
            } else if (named_simple && CheckKeyword(Keyword::SharedKey)) {
                arg.special = SpecialArgKind::SharedKey;
            } else if (named_simple && CheckKeyword(Keyword::Ref)) {
                arg.special = SpecialArgKind::Ref;
            }
            arg.name = ParsePropKeyName();
            Expect(TokenKind::Colon, "Expected ':'");
            arg.value = ParseExpr();
        } else {
            arg.value = ParseExpr();
        }

        arg.span = {origin_.id, start, Peek().span.begin};
        args.push_back(std::move(arg));

        if (!Match(TokenKind::Comma)) {
            if (closing_token == TokenKind::CloseParen) {
                break;
            }
            Match(TokenKind::Semicolon);
        }
    }

    return args;
}

UiNodePtr LumenParser::ParseUiNode()
{
    if (CheckKeyword(Keyword::If)) {
        return ParseConditionalNode();
    }
    if (CheckKeyword(Keyword::For)) {
        return ParseForLoopNode();
    }
    return ParseElementNode();
}

std::vector<UiNodePtr> LumenParser::ParseUiBlock()
{
    std::vector<UiNodePtr> children;
    Expect(TokenKind::OpenBrace, "Expected '{'");

    while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
        children.push_back(ParseUiNode());
    }

    Expect(TokenKind::CloseBrace, "Expected '}'");
    return children;
}

UiNodePtr LumenParser::ParseElementNode()
{
    const auto start = Peek().span.begin;
    ElementNode element;
    element.name = Expect(TokenKind::Identifier, "Expected UI element or component name").text;

    if (Match(TokenKind::OpenParen)) {
        element.args = ParsePropArgs(TokenKind::CloseParen);
        Expect(TokenKind::CloseParen, "Expected ')' after element arguments");
    }

    if (Match(TokenKind::OpenBrace)) {
        while (!Check(TokenKind::CloseBrace) && !Check(TokenKind::EndOfFile)) {
            if (CheckKeyword(Keyword::Motion)) {
                element.motions.push_back(ParseMotionRule());
            } else if (CheckKeyword(Keyword::Enter)) {
                element.enter_pose = ParseLifecyclePose(Keyword::Enter);
            } else if (CheckKeyword(Keyword::Exit)) {
                element.exit_pose = ParseLifecyclePose(Keyword::Exit);
            } else if (CheckKeyword(Keyword::Attach)) {
                element.attaches.push_back(ParseAttach());
            } else if (CheckKeyword(Keyword::Watch)) {
                element.watches.push_back(ParseWatch());
            } else {
                element.children.push_back(ParseUiNode());
            }
        }
        Expect(TokenKind::CloseBrace, "Expected '}' after element children");
    }

    auto node = std::make_shared<UiNode>();
    node->data = std::move(element);
    node->span = {origin_.id, start, Peek().span.begin};
    return node;
}

UiNodePtr LumenParser::ParseConditionalNode()
{
    const auto start = ExpectKeyword(Keyword::If, "Expected 'if'").span.begin;
    ConditionalNode cond;

    const bool has_paren = Match(TokenKind::OpenParen);
    cond.condition = ParseExpr();
    if (has_paren) {
        Expect(TokenKind::CloseParen, "Expected ')' after 'if' condition");
    }

    cond.then_children = ParseUiBlock();
    if (MatchKeyword(Keyword::Else)) {
        if (CheckKeyword(Keyword::If)) {
            cond.else_children.push_back(ParseConditionalNode());
        } else {
            cond.else_children = ParseUiBlock();
        }
    }

    auto node = std::make_shared<UiNode>();
    node->data = std::move(cond);
    node->span = {origin_.id, start, Peek().span.begin};
    return node;
}

UiNodePtr LumenParser::ParseForLoopNode()
{
    const auto start = ExpectKeyword(Keyword::For, "Expected 'for'").span.begin;
    ForLoopNode loop;

    loop.item_name = ExpectBindableName("Expected loop item name");
    ExpectKeyword(Keyword::In, "Expected 'in' after loop variable");
    loop.list_expr = ParseExpr();

    if (MatchKeyword(Keyword::Index)) {
        loop.index_name = ExpectBindableName("Expected loop index variable name");
    }
    if (MatchKeyword(Keyword::Count)) {
        loop.count_name = ExpectBindableName("Expected loop count variable name");
    }
    if (MatchKeyword(Keyword::Where)) {
        loop.filter_expr = ParseExpr();
    }

    ExpectKeyword(Keyword::Key, "Keyed 'for' loop requires 'key <expr>'");
    loop.key_expr = ParseExpr();
    loop.body = ParseUiBlock();

    auto node = std::make_shared<UiNode>();
    node->data = std::move(loop);
    node->span = {origin_.id, start, Peek().span.begin};
    return node;
}

} // namespace prism::lumen
