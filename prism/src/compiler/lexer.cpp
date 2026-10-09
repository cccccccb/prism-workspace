#include "prism/compiler/lexer.hpp"
#include "prism/compiler/error.hpp"
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace prism::compiler {
namespace {
bool IsAlpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool IsHexDigit(char c)
{
    return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
} // namespace

Lexer::Lexer(std::string source, bool strict, SourceOrigin origin)
    : source_(std::move(source)), strict_(strict), origin_(std::move(origin))
{
    if (strict_ && source_.size() > 1024 * 1024) {
        Error(Position(), "DSL source exceeds limit of 1 MiB");
    }
}

char Lexer::Peek() const
{
    return IsAtEnd() ? '\0' : source_[cursor_];
}

char Lexer::Advance()
{
    if (IsAtEnd()) {
        return '\0';
    }
    const char c = source_[cursor_++];
    if (c == '\r' || (c == '\n' && (cursor_ < 2 || source_[cursor_ - 2] != '\r'))) {
        ++line_;
        column_ = 1;
    } else if (c != '\n') {
        ++column_;
    }
    return c;
}

bool Lexer::IsAtEnd() const
{
    return cursor_ >= source_.size();
}

SourcePosition Lexer::Position() const
{
    return {cursor_, static_cast<std::uint32_t>(line_), column_};
}

Token Lexer::MakeToken(TokenType type, SourcePosition start, std::string text, double number) const
{
    return {type,
            std::move(text),
            number,
            static_cast<int>(start.line),
            {origin_.id, start, Position()}};
}

[[noreturn]] void Lexer::Error(SourcePosition start, const std::string &message) const
{
    throw CompilerError(origin_, {origin_.id, start, Position()}, message);
}

void Lexer::SkipWhitespaceAndComments()
{
    while (!IsAtEnd()) {
        const char c = Peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            Advance();
        } else if (c == '/' && cursor_ + 1 < source_.size() && source_[cursor_ + 1] == '/') {
            while (!IsAtEnd() && Peek() != '\n' && Peek() != '\r') {
                Advance();
            }
        } else {
            break;
        }
    }
}

Token Lexer::ScanIdentifierOrKeyword()
{
    const auto start = Position();
    while (!IsAtEnd() && (IsAlpha(Peek()) || IsDigit(Peek()) || Peek() == '_')) {
        Advance();
    }
    return MakeToken(TokenType::Identifier, start,
                     source_.substr(start.offset, cursor_ - start.offset));
}

Token Lexer::ReadRootIdentifier()
{
    SkipWhitespaceAndComments();
    if (IsAtEnd() || (!IsAlpha(Peek()) && Peek() != '_')) {
        Error(Position(), "expected root component identifier");
    }
    return ScanIdentifierOrKeyword();
}

Token Lexer::ScanDollarIdentifier()
{
    const auto start = Position();
    Advance();
    if (strict_ && !IsAlpha(Peek()) && Peek() != '_') {
        Error(start, "expected identifier after '$'");
    }
    const auto name_start = cursor_;
    while (!IsAtEnd() && (IsAlpha(Peek()) || IsDigit(Peek()) || Peek() == '_')) {
        Advance();
    }
    return MakeToken(TokenType::DollarIdentifier, start,
                     source_.substr(name_start, cursor_ - name_start));
}

Token Lexer::ScanString()
{
    const auto start = Position();
    Advance();
    std::string text;
    while (!IsAtEnd() && Peek() != '"') {
        if (Peek() == '\\') {
            const auto escape_start = Position();
            Advance();
            if (IsAtEnd()) {
                break;
            }
            const char escaped = Advance();
            switch (escaped) {
            case 'n':
                text += '\n';
                break;
            case 'r':
                text += '\r';
                break;
            case 't':
                text += '\t';
                break;
            case '"':
                text += '"';
                break;
            case '\\':
                text += '\\';
                break;
            default:
                if (strict_) {
                    Error(escape_start, "unsupported string escape");
                }
                text += escaped;
            }
        } else {
            if (strict_ && static_cast<unsigned char>(Peek()) < 0x20) {
                Error(Position(), "unescaped control character in string");
            }
            text += Advance();
        }
    }
    if (IsAtEnd() && strict_) {
        Error(start, "unterminated string");
    }
    if (!IsAtEnd()) {
        Advance();
    }
    return MakeToken(TokenType::StringLiteral, start, std::move(text));
}

Token Lexer::ScanNumber()
{
    const auto start = Position();
    const bool negative = Peek() == '-';
    if (negative) {
        Advance();
    }
    const auto numeric_start = cursor_;
    const bool hex = Peek() == '0' && cursor_ + 1 < source_.size() &&
                     (source_[cursor_ + 1] == 'x' || source_[cursor_ + 1] == 'X');
    if (hex) {
        Advance();
        Advance();
        while (!IsAtEnd() && IsHexDigit(Peek())) {
            Advance();
        }
        if (strict_ && cursor_ == numeric_start + 2) {
            Error(start, "invalid hex number");
        }
    } else {
        while (!IsAtEnd() && (IsDigit(Peek()) || Peek() == '.')) {
            Advance();
        }
    }
    const auto text = source_.substr(start.offset, cursor_ - start.offset);
    const auto *end = text.data() + text.size();
    double value = 0;
    std::from_chars_result parsed;
    if (hex) {
        std::uint64_t integer = 0;
        parsed = std::from_chars(text.data() + (negative ? 3 : 2), end, integer, 16);
        value = static_cast<double>(integer) * (negative ? -1 : 1);
    } else {
        parsed = std::from_chars(text.data(), end, value, std::chars_format::fixed);
    }
    if (strict_ && (parsed.ec != std::errc{} || !std::isfinite(value) || parsed.ptr != end)) {
        Error(start, "invalid or out-of-range number");
    }
    return MakeToken(TokenType::NumberLiteral, start, text, value);
}

Token Lexer::ScanHexColor()
{
    const auto start = Position();
    Advance();
    const auto digits_start = cursor_;
    while (!IsAtEnd() && IsHexDigit(Peek())) {
        Advance();
    }
    const auto hex = source_.substr(digits_start, cursor_ - digits_start);
    if (strict_ && hex.size() != 6 && hex.size() != 8) {
        Error(start, "color must have 6 or 8 hex digits");
    }
    auto value = static_cast<std::uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
    if (hex.size() == 6) {
        value = (value << 8) | 0xff;
    }
    return MakeToken(TokenType::NumberLiteral, start, "#" + hex, value);
}

std::vector<Token> Lexer::Tokenize()
{
    std::vector<Token> tokens;
    while (!IsAtEnd()) {
        SkipWhitespaceAndComments();
        if (IsAtEnd()) {
            break;
        }
        if (strict_ && tokens.size() >= 65535) {
            Error(Position(), "DSL token count exceeds limit of 65536");
        }

        const char c = Peek();
        if (IsAlpha(c) || c == '_') {
            tokens.push_back(ScanIdentifierOrKeyword());
        } else if (c == '$') {
            tokens.push_back(ScanDollarIdentifier());
        } else if (c == '"') {
            tokens.push_back(ScanString());
        } else if (c == '#') {
            tokens.push_back(ScanHexColor());
        } else if (IsDigit(c) ||
                   (c == '-' && cursor_ + 1 < source_.size() && IsDigit(source_[cursor_ + 1]))) {
            tokens.push_back(ScanNumber());
        } else {
            const auto start = Position();
            Advance();
            TokenType type;
            switch (c) {
            case '.':
                type = TokenType::Dot;
                break;
            case '{':
                type = TokenType::OpenBrace;
                break;
            case '}':
                type = TokenType::CloseBrace;
                break;
            case '(':
                type = TokenType::OpenParen;
                break;
            case ')':
                type = TokenType::CloseParen;
                break;
            case '[':
                type = TokenType::OpenBracket;
                break;
            case ']':
                type = TokenType::CloseBracket;
                break;
            case ':':
                type = TokenType::Colon;
                break;
            case ',':
                type = TokenType::Comma;
                break;
            case ';':
                type = TokenType::Semicolon;
                break;
            case '=':
                type = TokenType::Equal;
                break;
            default:
                if (strict_) {
                    Error(start, "unexpected character in DSL source");
                }
                continue;
            }
            tokens.push_back(MakeToken(type, start, std::string(1, c)));
        }
    }
    tokens.push_back(MakeToken(TokenType::EndOfFile, Position(), ""));
    return tokens;
}

} // namespace prism::compiler
