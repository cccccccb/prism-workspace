#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace prism::compiler {

struct SourceId {
    std::uint32_t value{0};
    bool operator==(const SourceId &) const = default;
};

// Offsets and columns count UTF-8 bytes. Ranges are half-open; CRLF is one newline.
struct SourcePosition {
    std::size_t offset{0};
    std::uint32_t line{1};
    std::uint32_t column{1};
    bool operator==(const SourcePosition &) const = default;
};

struct SourceSpan {
    SourceId source;
    SourcePosition begin;
    SourcePosition end;
    bool operator==(const SourceSpan &) const = default;
};

// The caller assigns IDs within its source set; no global or release identity.
struct SourceOrigin {
    SourceId id{1};
    std::string uri{"<memory>"};
};

} // namespace prism::compiler
