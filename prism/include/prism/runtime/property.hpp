#pragma once
#include "prism/contracts/display_list.hpp"
#include <cstdint>
#include <string>
#include <variant>

namespace prism::runtime {
enum class Dirty : std::uint8_t { None = 0, Layout = 1, Paint = 2, Composite = 4 };

constexpr Dirty operator|(Dirty a, Dirty b)
{
    return static_cast<Dirty>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}

constexpr bool Has(Dirty value, Dirty bit)
{
    return (static_cast<unsigned>(value) & static_cast<unsigned>(bit)) != 0;
}
enum class DslProperty {
    Width,
    Height,
    Font,
    Spacing,
    Background,
    Foreground,
    Padding,
    Radius,
    Clip,
    Action,
    Text,
    Source,
    Align,
    Justify,
    Flex,
    Inset,
    PaddingX,
    PaddingY,
    Anchor,
    Overflow,
    BorderWidth,
    BorderColor,
    ShadowBlur,
    ShadowY,
    ShadowColor,
    InnerShadowBlur,
    InnerShadowColor,
    Icon,
    Value,
    Checked,
    ImageFit,
    BackdropBlur,
    Material,
    InputShape,
    InnerShadowY,
    Visible,
    TranslateX,
    TranslateY,
    ScaleX,
    ScaleY,
    OriginX,
    OriginY,
    Opacity,
    MinViewportWidth,
    MaxViewportWidth,
    MinViewportHeight,
    MaxViewportHeight,
    Enabled,
    LineHeight,
    SelectedKey,
    OptionKey,
    Minimum,
    Maximum,
    Step,
    SliderPart,
    ScrollSpeed,
    ScrollPart,
    PopupFor,
    TooltipFor,
    TooltipDelayMs,
    HoverAction,
    ShadowX,
    ShadowSpread,
    ShadowStyle,
    X,
    Y,
    Placeholder,
    PlaceholderColor,
    Last = PlaceholderColor
};

struct PropertyMask {
    std::uint64_t lo{0};
    std::uint64_t hi{0};

    static constexpr PropertyMask All() noexcept
    {
        return {~0ULL, ~0ULL};
    }

    static constexpr PropertyMask Bit(DslProperty id) noexcept
    {
        const auto bit = static_cast<unsigned>(id);
        if (bit < 64U) {
            return {1ULL << bit, 0ULL};
        }
        return {0ULL, 1ULL << (bit - 64U)};
    }

    constexpr PropertyMask operator|(PropertyMask rhs) const noexcept
    {
        return {lo | rhs.lo, hi | rhs.hi};
    }

    constexpr PropertyMask &operator|=(PropertyMask rhs) noexcept
    {
        lo |= rhs.lo;
        hi |= rhs.hi;
        return *this;
    }

    constexpr PropertyMask operator&(PropertyMask rhs) const noexcept
    {
        return {lo & rhs.lo, hi & rhs.hi};
    }

    constexpr explicit operator bool() const noexcept
    {
        return (lo | hi) != 0ULL;
    }

    constexpr bool operator==(const PropertyMask &) const noexcept = default;
};

using PropertyValue =
    std::variant<double, bool, std::string, contracts::Color, contracts::ResourceId>;

struct PropertyAssignment {
    DslProperty id;
    PropertyValue value;

    bool operator==(const PropertyAssignment &) const = default;
};

struct PropertyBinding {
    std::string name;
    DslProperty target;
};

struct ThemeRef {
    std::string name;
    DslProperty target;

    bool operator==(const ThemeRef &) const = default;
};

struct GradientSpecRef {
    std::string spec;
    DslProperty target;

    bool operator==(const GradientSpecRef &) const = default;
};

struct NodePatch {
    std::uint64_t source_key{0};
    DslProperty property{DslProperty::Width};
    std::variant<PropertyValue, ThemeRef, GradientSpecRef> value;
};
} // namespace prism::runtime
