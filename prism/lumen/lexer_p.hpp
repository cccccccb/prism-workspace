#pragma once

#include "prism/compiler/source.hpp"
#include "prism/lumen/ast.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::lumen {

class LumenLexer {
public:
    LumenLexer(std::string_view source, compiler::SourceOrigin origin = {});

    std::vector<Token> Tokenize();

private:
    char Peek(std::size_t lookahead = 0) const noexcept;
    char Advance() noexcept;
    bool IsAtEnd() const noexcept;
    compiler::SourcePosition Position() const noexcept;
    void SkipWhitespaceAndComments();

    Token ScanIdentifierOrKeyword();
    Token ScanThemeToken();
    Token ScanDotOrEnum();
    Token ScanNumber();
    Token ScanHexColor();
    Token ScanString(bool continuing_interp);
    Token ScanOperatorOrPunctuation();

    Token MakeToken(TokenKind kind, compiler::SourcePosition start, std::string text) const;
    [[noreturn]] void Error(compiler::SourcePosition start, std::string message) const;

    std::string source_;
    compiler::SourceOrigin origin_;
    std::size_t cursor_{0};
    std::uint32_t line_{1};
    std::uint32_t column_{1};
    std::vector<std::uint32_t> interp_brace_depths_;
    TokenKind last_emitted_{TokenKind::EndOfFile};
};

} // namespace prism::lumen
