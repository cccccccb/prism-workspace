#pragma once

#include "prism/compiler/source.hpp"
#include <stdexcept>
#include <string>
#include <utility>

namespace prism::compiler {

class CompilerError : public std::runtime_error {
public:
    CompilerError(int line, std::string message)
        : std::runtime_error("DSL line " + std::to_string(line) + ": " + message), line_(line),
          message_(std::move(message))
    {
    }

    CompilerError(const SourceOrigin &origin, SourceSpan span, std::string message)
        : std::runtime_error(origin.uri + ":" + std::to_string(span.begin.line) + ":" +
                             std::to_string(span.begin.column) + ": " + message),
          line_(static_cast<int>(span.begin.line)), message_(std::move(message)), origin_(origin),
          span_(span)
    {
    }

    int Line() const noexcept
    {
        return line_;
    }

    const std::string &Message() const noexcept
    {
        return message_;
    }

    const SourceOrigin &Origin() const noexcept
    {
        return origin_;
    }

    const SourceSpan &Span() const noexcept
    {
        return span_;
    }

private:
    int line_;
    std::string message_;
    SourceOrigin origin_;
    SourceSpan span_;
};

} // namespace prism::compiler
