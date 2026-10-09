#include "dsl_syntax_p.hpp"
#include <utility>

namespace prism::runtime::syntax_detail {
using compiler::TokenType;

SyntaxValue DocumentParser::ParseValue(unsigned depth, bool constant)
{
    if (++value_count_ > 65536 || depth > 64) {
        Error("value nesting or count exceeds limit");
    }
    const auto start = Current().span;
    SyntaxValue result;
    if (Is(TokenType::StringLiteral)) {
        result.data = Require(TokenType::StringLiteral, "string expected").text;
    } else if (Is(TokenType::DollarIdentifier)) {
        if (constant) {
            Error("constant expression cannot contain a binding");
        }
        const auto token = Require(TokenType::DollarIdentifier, "binding expected");
        SyntaxName name{token.text, token.span};
        ParseNameTail(name);
        result.data = BindingValue{std::move(name.text)};
    } else if (Keyword("true") || Keyword("false")) {
        result.data = MatchKeyword("true");
        if (!std::get<bool>(result.data)) {
            RequireKeyword("false");
        }
    } else if (Is(TokenType::Identifier)) {
        const auto name = ParseName();
        if (Is(TokenType::OpenParen)) {
            if (constant) {
                Error("constant expression cannot contain a call");
            }
            auto arguments = ParseArguments(depth + 1);
            result.data = std::make_shared<const SyntaxCall>(
                SyntaxCall{name.text, std::move(arguments), ThroughPrevious(start), name.span});
        } else {
            result.data = IdentifierValue{name.text};
        }
    } else if (Is(TokenType::NumberLiteral)) {
        const auto token = Require(TokenType::NumberLiteral, "number expected");
        if (token.text.starts_with('#')) {
            result.data = ColorValue{static_cast<std::uint32_t>(token.number_value)};
        } else {
            result.data = token.number_value;
        }
    } else if (Match(TokenType::OpenBracket)) {
        SyntaxValue::List values;
        if (!Is(TokenType::CloseBracket)) {
            do {
                values.push_back(ParseValue(depth + 1, constant));
            } while (Match(TokenType::Comma) && !Is(TokenType::CloseBracket));
        }
        Require(TokenType::CloseBracket, "expected ']' after list");
        result.data = std::move(values);
    } else {
        Error("expected a value");
    }
    result.span = ThroughPrevious(start);
    return result;
}

std::vector<SyntaxArgument> DocumentParser::ParseArguments(unsigned depth)
{
    Require(TokenType::OpenParen, "expected '(' before arguments");
    std::vector<SyntaxArgument> arguments;
    while (!Is(TokenType::CloseParen)) {
        if (Is(TokenType::EndOfFile)) {
            Error("expected ')' after arguments");
        }
        if (++argument_count_ > 65536) {
            Error("AST argument count exceeds limit of 65536");
        }
        const auto start = Current().span;
        SyntaxArgument argument;
        argument.line = Current().line;
        if (Is(TokenType::Identifier) && Next().type == TokenType::Colon) {
            const auto name = ParseIdentifier();
            argument.name = name.text;
            argument.name_span = name.span;
            Require(TokenType::Colon, "expected ':' after argument name");
        }
        argument.value = ParseValue(depth, false);
        argument.span = ThroughPrevious(start);
        arguments.push_back(std::move(argument));
        if (!Match(TokenType::Comma)) {
            break;
        }
    }
    Require(TokenType::CloseParen, "expected ')' after arguments");
    return arguments;
}

SyntaxNode DocumentParser::ParseNode(unsigned depth)
{
    if (depth > 64 || ++node_count_ > 8192) {
        Error("component nesting or count exceeds limit");
    }
    const auto name = ParseName();
    SyntaxNode node;
    node.name = name.text;
    node.line = static_cast<int>(name.span.begin.line);
    node.name_span = name.span;
    if (Is(TokenType::OpenParen)) {
        node.arguments = ParseArguments(0);
    }
    if (Match(TokenType::OpenBrace)) {
        node.has_child_block = true;
        while (!Is(TokenType::CloseBrace)) {
            if (Is(TokenType::EndOfFile)) {
                Error("expected '}' after children");
            }
            node.children.push_back(ParseNode(depth + 1));
        }
        Require(TokenType::CloseBrace, "expected '}' after children");
    }
    while (Match(TokenType::Dot)) {
        const auto start = tokens_[index_ - 1].span;
        const auto modifier_name = ParseName();
        SyntaxModifier modifier;
        modifier.name = modifier_name.text;
        modifier.line = static_cast<int>(start.begin.line);
        modifier.name_span = modifier_name.span;
        modifier.arguments = ParseArguments(0);
        modifier.span = ThroughPrevious(start);
        node.modifiers.push_back(std::move(modifier));
    }
    node.span = ThroughPrevious(name.span);
    return node;
}
} // namespace prism::runtime::syntax_detail
