#pragma once

#include "prism/contracts/types.hpp"

#include <cstdint>
#include <string>

namespace prism::contracts {

enum class FontWeight : std::uint16_t {
    Thin = 100,
    Light = 300,
    Regular = 400,
    Medium = 500,
    SemiBold = 600,
    Bold = 700,
    Black = 900,
};

enum class FontSlant : std::uint8_t {
    Normal = 0,
    Italic = 1,
    Oblique = 2,
};

enum class TextAlign : std::uint8_t {
    Start = 0,
    Center = 1,
    End = 2,
};

enum class TextWrap : std::uint8_t {
    None = 0,
    Word = 1,
    Anywhere = 2,
};

enum class TextMotion : std::uint8_t {
    None = 0,
    NumericRoll = 1,
    CrossSlide = 2,
};

struct FontSpec {
    std::string family;
    FontWeight weight{FontWeight::Regular};
    FontSlant slant{FontSlant::Normal};
    double size{16.0};
    double letter_spacing{0.0};
    bool tabular_figures{false};

    bool operator==(const FontSpec &) const = default;
};

struct ParagraphStyle {
    double max_width{0.0};
    double line_height{0.0};
    TextAlign align{TextAlign::Start};
    TextWrap wrap{TextWrap::None};
    std::uint32_t max_lines{0};
    bool ellipsis{false};

    bool operator==(const ParagraphStyle &) const = default;
};

struct RegisteredFontDesc {
    ResourceId id{};
    std::string path;
    int face_index{0};

    bool operator==(const RegisteredFontDesc &) const = default;
};

} // namespace prism::contracts
