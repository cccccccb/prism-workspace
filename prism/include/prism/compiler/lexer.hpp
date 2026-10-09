#pragma once

#include "prism/compiler/source.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace prism::compiler {

enum class TokenType {
    Identifier,       // e.g. VStack, Text, blur
    DollarIdentifier, // e.g. $track_title
    StringLiteral,    // e.g. "Media Library"
    NumberLiteral,    // e.g. 18, 0.75
    Dot,              // .
    OpenBrace,        // {
    CloseBrace,       // }
    OpenParen,        // (
    CloseParen,       // )
    OpenBracket,      // [
    CloseBracket,     // ]
    Colon,            // :
    Comma,            // ,
    Semicolon,        // ;
    Equal,            // =
    EndOfFile
};

struct Token {
    TokenType type;
    std::string text;
    double number_value{0.0};
    int line{1};
    SourceSpan span{};
};

class Lexer {
public:
    explicit Lexer(std::string source, bool strict = false, SourceOrigin origin = {});

    std::vector<Token> Tokenize();
    // Reads only the first identifier after whitespace and line comments.
    Token ReadRootIdentifier();

private:
    char Peek() const;
    char Advance();
    bool IsAtEnd() const;
    void SkipWhitespaceAndComments();

    Token ScanIdentifierOrKeyword();
    Token ScanDollarIdentifier();
    Token ScanString();
    Token ScanNumber();
    Token ScanHexColor();
    SourcePosition Position() const;
    Token MakeToken(TokenType type, SourcePosition start, std::string text,
                    double number = 0.0) const;
    [[noreturn]] void Error(SourcePosition start, const std::string &message) const;

    std::string source_;
    size_t cursor_{0};
    int line_{1};
    std::uint32_t column_{1};
    bool strict_{false};
    SourceOrigin origin_;
};

} // namespace prism::compiler
