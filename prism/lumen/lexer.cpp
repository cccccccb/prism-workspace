#include "lexer_p.hpp"

#include "prism/compiler/error.hpp"

#include <array>
#include <cctype>
#include <charconv>

namespace prism::lumen {

namespace {

constexpr std::array<std::pair<std::string_view, Keyword>, 59> kKeywords = {{
    {"use", Keyword::Use},
    {"as", Keyword::As},
    {"pub", Keyword::Pub},
    {"struct", Keyword::Struct},
    {"const", Keyword::Const},
    {"preset", Keyword::Preset},
    {"component", Keyword::Component},
    {"view", Keyword::View},
    {"app", Keyword::App},
    {"preview", Keyword::Preview},
    {"theme", Keyword::Theme},
    {"motion", Keyword::Motion},
    {"state", Keyword::State},
    {"local", Keyword::Local},
    {"actions", Keyword::Actions},
    {"regions", Keyword::Regions},
    {"layout", Keyword::Layout},
    {"on", Keyword::On},
    {"focusRing", Keyword::FocusRing},
    {"enter", Keyword::Enter},
    {"exit", Keyword::Exit},
    {"behavior", Keyword::Behavior},
    {"channel", Keyword::Channel},
    {"using", Keyword::Using},
    {"attach", Keyword::Attach},
    {"watch", Keyword::Watch},
    {"let", Keyword::Let},
    {"index", Keyword::Index},
    {"count", Keyword::Count},
    {"self", Keyword::Self},
    {"parent", Keyword::Parent},
    {"child", Keyword::Child},
    {"ref", Keyword::Ref},
    {"follow", Keyword::Follow},
    {"hysteresis", Keyword::Hysteresis},
    {"snapOnEnter", Keyword::SnapOnEnter},
    {"if", Keyword::If},
    {"else", Keyword::Else},
    {"for", Keyword::For},
    {"in", Keyword::In},
    {"where", Keyword::Where},
    {"key", Keyword::Key},
    {"sharedKey", Keyword::SharedKey},
    {"set", Keyword::Set},
    {"toggle", Keyword::Toggle},
    {"true", Keyword::True},
    {"false", Keyword::False},
    {"asset", Keyword::Asset},
    {"list", Keyword::List},
    {"model", Keyword::Model},
    {"models", Keyword::Models},
    {"query", Keyword::Query},
    {"pager", Keyword::Pager},
    {"order", Keyword::Order},
    {"by", Keyword::By},
    {"asc", Keyword::Asc},
    {"desc", Keyword::Desc},
    {"page", Keyword::Page},
    {"size", Keyword::Size},
}};

static bool IsIdentStart(char ch) noexcept
{
    const auto u = static_cast<unsigned char>(ch);
    return std::isalpha(u) != 0 || ch == '_';
}

static bool IsIdentContinue(char ch) noexcept
{
    const auto u = static_cast<unsigned char>(ch);
    return std::isalnum(u) != 0 || ch == '_';
}

static bool IsHexDigit(char ch) noexcept
{
    const auto u = static_cast<unsigned char>(ch);
    return std::isxdigit(u) != 0;
}

static std::uint32_t HexValue(char ch) noexcept
{
    if (ch >= '0' && ch <= '9') {
        return static_cast<std::uint32_t>(ch - '0');
    }
    if (ch >= 'a' && ch <= 'f') {
        return static_cast<std::uint32_t>(10 + (ch - 'a'));
    }
    return static_cast<std::uint32_t>(10 + (ch - 'A'));
}

static Keyword LookupKeyword(std::string_view text) noexcept
{
    for (const auto &[word, kw] : kKeywords) {
        if (word == text) {
            return kw;
        }
    }
    return Keyword::None;
}

static bool PrecedesMemberAccess(TokenKind kind) noexcept
{
    return kind == TokenKind::Identifier || kind == TokenKind::Keyword ||
           kind == TokenKind::CloseParen || kind == TokenKind::CloseBracket ||
           kind == TokenKind::ThemeToken;
}

} // namespace

LumenLexer::LumenLexer(std::string_view source, compiler::SourceOrigin origin)
    : source_(source), origin_(std::move(origin))
{
}

char LumenLexer::Peek(std::size_t lookahead) const noexcept
{
    const std::size_t pos = cursor_ + lookahead;
    return pos < source_.size() ? source_[pos] : '\0';
}

char LumenLexer::Advance() noexcept
{
    const char ch = source_[cursor_++];
    if (ch == '\r') {
        if (cursor_ < source_.size() && source_[cursor_] == '\n') {
            ++cursor_;
        }
        ++line_;
        column_ = 1;
        return '\n';
    }
    if (ch == '\n') {
        ++line_;
        column_ = 1;
    } else {
        ++column_;
    }
    return ch;
}

bool LumenLexer::IsAtEnd() const noexcept
{
    return cursor_ >= source_.size();
}

compiler::SourcePosition LumenLexer::Position() const noexcept
{
    return {cursor_, line_, column_};
}

void LumenLexer::SkipWhitespaceAndComments()
{
    while (!IsAtEnd()) {
        const char ch = Peek();
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            Advance();
            continue;
        }
        if (ch == '/' && Peek(1) == '/') {
            while (!IsAtEnd() && Peek() != '\n' && Peek() != '\r') {
                Advance();
            }
            continue;
        }
        if (ch == '/' && Peek(1) == '*') {
            const auto start = Position();
            Advance();
            Advance();
            bool closed = false;
            while (!IsAtEnd()) {
                if (Peek() == '*' && Peek(1) == '/') {
                    Advance();
                    Advance();
                    closed = true;
                    break;
                }
                Advance();
            }
            if (!closed) {
                Error(start, "Unterminated block comment");
            }
            continue;
        }
        break;
    }
}

Token LumenLexer::MakeToken(TokenKind kind, compiler::SourcePosition start, std::string text) const
{
    Token token;
    token.kind = kind;
    token.text = std::move(text);
    token.span = {origin_.id, start, Position()};
    return token;
}

void LumenLexer::Error(compiler::SourcePosition start, std::string message) const
{
    throw compiler::CompilerError(origin_, {origin_.id, start, Position()}, std::move(message));
}

Token LumenLexer::ScanIdentifierOrKeyword()
{
    const auto start = Position();
    std::string text;
    while (!IsAtEnd() && IsIdentContinue(Peek())) {
        text.push_back(Advance());
    }

    const Keyword kw = LookupKeyword(text);
    Token token = MakeToken(kw == Keyword::None ? TokenKind::Identifier : TokenKind::Keyword, start,
                            std::move(text));
    token.keyword = kw;
    return token;
}

Token LumenLexer::ScanThemeToken()
{
    const auto start = Position();
    Advance(); // '@'

    if (!IsIdentStart(Peek())) {
        return MakeToken(TokenKind::At, start, "@");
    }

    std::string name;
    while (!IsAtEnd() && IsIdentContinue(Peek())) {
        name.push_back(Advance());
    }

    return MakeToken(TokenKind::ThemeToken, start, std::move(name));
}

Token LumenLexer::ScanDotOrEnum()
{
    const auto start = Position();
    Advance(); // '.'

    if (!PrecedesMemberAccess(last_emitted_) && IsIdentStart(Peek())) {
        std::string name;
        while (!IsAtEnd() && (IsIdentContinue(Peek()) || Peek() == '-')) {
            name.push_back(Advance());
        }
        return MakeToken(TokenKind::EnumLiteral, start, std::move(name));
    }

    return MakeToken(TokenKind::Dot, start, ".");
}

Token LumenLexer::ScanNumber()
{
    const auto start = Position();
    std::string text;
    bool has_dot = false;

    while (!IsAtEnd()) {
        const char ch = Peek();
        if (std::isdigit(static_cast<unsigned char>(ch)) != 0) {
            text.push_back(Advance());
        } else if (ch == '.' && !has_dot &&
                   std::isdigit(static_cast<unsigned char>(Peek(1))) != 0) {
            has_dot = true;
            text.push_back(Advance());
        } else {
            break;
        }
    }

    double value = 0.0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{}) {
        Error(start, "Invalid numeric literal: " + text);
    }

    Token token = MakeToken(TokenKind::NumberLiteral, start, std::move(text));
    token.number_value = value;
    return token;
}

Token LumenLexer::ScanHexColor()
{
    const auto start = Position();
    Advance(); // '#'

    std::string hex;
    while (!IsAtEnd() && IsHexDigit(Peek())) {
        hex.push_back(Advance());
    }
    if (hex.size() != 6 && hex.size() != 8) {
        Error(start, "Color literal must have 6 or 8 hex digits");
    }

    std::uint32_t rgba = 0;
    for (const char ch : hex) {
        rgba = (rgba << 4U) | HexValue(ch);
    }
    if (hex.size() == 6) {
        rgba = (rgba << 8U) | 0xFFU;
    }

    Token token = MakeToken(TokenKind::ColorLiteral, start, "#" + hex);
    token.color_rgba = rgba;
    return token;
}

Token LumenLexer::ScanString(bool continuing_interp)
{
    const auto start = Position();
    if (!continuing_interp) {
        Advance(); // '"'
    }

    std::string text;
    while (!IsAtEnd()) {
        const char ch = Peek();
        if (ch == '"') {
            Advance();
            const TokenKind kind =
                continuing_interp ? TokenKind::StringInterpTail : TokenKind::StringLiteral;
            return MakeToken(kind, start, std::move(text));
        }
        if (ch == '$' && Peek(1) == '{') {
            Advance();
            Advance();
            interp_brace_depths_.push_back(0);
            const TokenKind kind =
                continuing_interp ? TokenKind::StringInterpMid : TokenKind::StringInterpHead;
            return MakeToken(kind, start, std::move(text));
        }
        if (ch == '\\') {
            Advance();
            if (IsAtEnd()) {
                Error(start, "Unterminated string escape");
            }
            const char esc = Advance();
            if (esc == 'n') {
                text.push_back('\n');
            } else if (esc == 't') {
                text.push_back('\t');
            } else if (esc == 'r') {
                text.push_back('\r');
            } else if (esc == '"' || esc == '\\' || esc == '$') {
                text.push_back(esc);
            } else {
                Error(start, std::string("Unknown string escape: \\") + esc);
            }
            continue;
        }
        if (ch == '\n' || ch == '\r') {
            Error(start, "Unterminated string literal");
        }
        text.push_back(Advance());
    }

    Error(start, "Unterminated string literal");
}

Token LumenLexer::ScanOperatorOrPunctuation()
{
    const auto start = Position();
    const char ch = Advance();
    const char next = Peek();

    if (ch == '=' && next == '=') {
        Advance();
        return MakeToken(TokenKind::EqualEqual, start, "==");
    }
    if (ch == '!' && next == '=') {
        Advance();
        return MakeToken(TokenKind::BangEqual, start, "!=");
    }
    if (ch == '<' && next == '=') {
        Advance();
        return MakeToken(TokenKind::LessEqual, start, "<=");
    }
    if (ch == '>' && next == '=') {
        Advance();
        return MakeToken(TokenKind::GreaterEqual, start, ">=");
    }
    if (ch == '&' && next == '&') {
        Advance();
        return MakeToken(TokenKind::AndAnd, start, "&&");
    }
    if (ch == '|' && next == '|') {
        Advance();
        return MakeToken(TokenKind::OrOr, start, "||");
    }
    if (ch == '-' && next == '>') {
        Advance();
        return MakeToken(TokenKind::Arrow, start, "->");
    }
    if (ch == ':' && next == ':') {
        Advance();
        return MakeToken(TokenKind::ColonColon, start, "::");
    }

    constexpr std::array<std::pair<char, TokenKind>, 19> kSingleChar = {{
        {'{', TokenKind::OpenBrace},  {'}', TokenKind::CloseBrace},  {'(', TokenKind::OpenParen},
        {')', TokenKind::CloseParen}, {'[', TokenKind::OpenBracket}, {']', TokenKind::CloseBracket},
        {'<', TokenKind::Less},       {'>', TokenKind::Greater},     {'=', TokenKind::Equal},
        {'!', TokenKind::Bang},       {'+', TokenKind::Plus},        {'-', TokenKind::Minus},
        {'*', TokenKind::Star},       {'/', TokenKind::Slash},       {'%', TokenKind::Percent},
        {'?', TokenKind::Question},   {':', TokenKind::Colon},       {',', TokenKind::Comma},
        {'|', TokenKind::Pipe},
    }};

    for (const auto &[symbol, kind] : kSingleChar) {
        if (ch == symbol) {
            return MakeToken(kind, start, std::string(1, ch));
        }
    }
    if (ch == ';') {
        return MakeToken(TokenKind::Semicolon, start, ";");
    }

    Error(start, std::string("Unexpected character: ") + ch);
}

std::vector<Token> LumenLexer::Tokenize()
{
    std::vector<Token> tokens;
    while (true) {
        SkipWhitespaceAndComments();
        if (IsAtEnd()) {
            tokens.push_back(MakeToken(TokenKind::EndOfFile, Position(), ""));
            break;
        }

        const char ch = Peek();
        Token token;

        if (!interp_brace_depths_.empty() && ch == '}' && interp_brace_depths_.back() == 0) {
            Advance();
            interp_brace_depths_.pop_back();
            token = ScanString(true);
        } else if (IsIdentStart(ch)) {
            token = ScanIdentifierOrKeyword();
        } else if (ch == '@') {
            token = ScanThemeToken();
        } else if (ch == '.') {
            token = ScanDotOrEnum();
        } else if (std::isdigit(static_cast<unsigned char>(ch)) != 0) {
            token = ScanNumber();
        } else if (ch == '#') {
            token = ScanHexColor();
        } else if (ch == '"') {
            token = ScanString(false);
        } else if (ch == '\'') {
            const auto start = Position();
            Advance();
            std::string single_text;
            while (!IsAtEnd() && Peek() != '\'') {
                if (Peek() == '\\') {
                    Advance();
                    if (!IsAtEnd()) {
                        single_text.push_back(Advance());
                    }
                    continue;
                }
                if (Peek() == '\n' || Peek() == '\r') {
                    Error(start, "Unterminated single-quoted string literal");
                }
                single_text.push_back(Advance());
            }
            if (IsAtEnd()) {
                Error(start, "Unterminated single-quoted string literal");
            }
            Advance();
            token = MakeToken(TokenKind::StringLiteral, start, std::move(single_text));
        } else {
            token = ScanOperatorOrPunctuation();
            if (!interp_brace_depths_.empty()) {
                if (token.kind == TokenKind::OpenBrace) {
                    ++interp_brace_depths_.back();
                } else if (token.kind == TokenKind::CloseBrace && interp_brace_depths_.back() > 0) {
                    --interp_brace_depths_.back();
                }
            }
        }

        last_emitted_ = token.kind;
        tokens.push_back(std::move(token));
    }

    return tokens;
}

} // namespace prism::lumen
