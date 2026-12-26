#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace prism::ui {

enum class ValueType : std::uint8_t {
    Void = 0,
    String = 1,
    Number = 2,
    Bool = 3,
    Color = 4,
    Icon = 5,
    Asset = 6,
    ActionRef = 7,
    Enum = 8,
    Struct = 9,
    List = 10,
};

enum class ControlKind : std::uint8_t {
    Card = 0,
    VStack,
    HStack,
    Grid,
    Text,
    Image,
    Icon,
    IconButton,
    Progress,
    Toggle,
    Checkbox,
    RadioGroup,
    Radio,
    SegmentGroup,
    Segment,
    Slider,
    Separator,
    InteractionTarget,
    Visual,
    TextField,
    TextArea,
    ScrollView,
    Popup,
    Menu,
    MenuItem,
    MenuBack,
    Tooltip,
    VideoSurface,
    Slot,
    Conditional,
    KeyedList,
    Count,
};

inline constexpr std::size_t kControlCount = static_cast<std::size_t>(ControlKind::Count);

enum class PropId : std::uint16_t {
    Width = 0,
    Height,
    X,
    Y,
    Flex,
    Spacing,
    Padding,
    PaddingX,
    PaddingY,
    Inset,
    Columns,
    RowHeight,
    CornerRadius,
    Clip,
    Align,
    Justify,
    Anchor,
    Overflow,
    Background,
    Foreground,
    BorderWidth,
    BorderColor,
    ShadowBlur,
    ShadowX,
    ShadowY,
    ShadowSpread,
    ShadowStyle,
    ShadowColor,
    InnerShadowBlur,
    InnerShadowY,
    InnerShadowColor,
    BackdropBlur,
    Material,
    InputShape,
    Font,
    LineHeight,
    Text,
    Placeholder,
    PlaceholderColor,
    Icon,
    Source,
    ImageFit,
    Value,
    Checked,
    Visible,
    Enabled,
    SelectedKey,
    OptionKey,
    Minimum,
    Maximum,
    Step,
    SliderPart,
    ScrollSpeed,
    ScrollPart,
    Opacity,
    TranslateX,
    TranslateY,
    ScaleX,
    ScaleY,
    OriginX,
    OriginY,
    Action,
    OnEdit,
    Tooltip,
    TooltipDelayMs,
    PopupFor,
    GestureAction,
    GestureThreshold,
    SlotTarget,
    A11yRole,
    A11yLabel,
    A11yValue,
    A11ySelected,
    A11yExpose,
    StreamId,
    OnChange,
    OnCommit,
    OnHover,
    OnHoverLeave,
    MinViewportWidth,
    MaxViewportWidth,
    MinViewportHeight,
    MaxViewportHeight,
    TooltipFor,
    FontFamily,
    FontWeight,
    FontStyle,
    LetterSpacing,
    TextAlign,
    TextWrap,
    MaxLines,
    Ellipsis,
    Placement,
    AnchorAlign,
    Gap,
    Arrow,
    DismissPolicy,
    Backdrop,
    FitWidth,
    FitHeight,
    MinWidth,
    MaxWidth,
    MinHeight,
    MaxHeight,
    TextMotion,
    SurfaceAnchor,
    Count,
};

inline constexpr std::size_t kPropCount = static_cast<std::size_t>(PropId::Count);
inline constexpr std::size_t kPropMaskWords = (kPropCount + 63U) / 64U;

struct PropertyMask {
    std::array<std::uint64_t, kPropMaskWords> words{};

    static constexpr PropertyMask All() noexcept
    {
        PropertyMask mask{};
        for (std::size_t i = 0; i < kPropCount; ++i) {
            mask.words[i / 64U] |= (1ULL << (i % 64U));
        }
        return mask;
    }

    static constexpr PropertyMask Bit(PropId id) noexcept
    {
        PropertyMask mask{};
        const auto index = static_cast<std::size_t>(id);
        if (index < kPropCount) {
            mask.words[index / 64U] = 1ULL << (index % 64U);
        }
        return mask;
    }

    constexpr bool Test(PropId id) const noexcept
    {
        const auto index = static_cast<std::size_t>(id);
        return index < kPropCount && ((words[index / 64U] & (1ULL << (index % 64U))) != 0ULL);
    }

    constexpr void Set(PropId id) noexcept
    {
        const auto index = static_cast<std::size_t>(id);
        if (index < kPropCount) {
            words[index / 64U] |= (1ULL << (index % 64U));
        }
    }

    constexpr PropertyMask operator|(const PropertyMask &rhs) const noexcept
    {
        PropertyMask out{};
        for (std::size_t i = 0; i < kPropMaskWords; ++i) {
            out.words[i] = words[i] | rhs.words[i];
        }
        return out;
    }

    constexpr PropertyMask &operator|=(const PropertyMask &rhs) noexcept
    {
        for (std::size_t i = 0; i < kPropMaskWords; ++i) {
            words[i] |= rhs.words[i];
        }
        return *this;
    }

    constexpr PropertyMask operator&(const PropertyMask &rhs) const noexcept
    {
        PropertyMask out{};
        for (std::size_t i = 0; i < kPropMaskWords; ++i) {
            out.words[i] = words[i] & rhs.words[i];
        }
        return out;
    }

    constexpr PropertyMask operator~() const noexcept
    {
        PropertyMask out = All();
        for (std::size_t i = 0; i < kPropMaskWords; ++i) {
            out.words[i] &= ~words[i];
        }
        return out;
    }

    constexpr PropertyMask operator-(const PropertyMask &rhs) const noexcept
    {
        PropertyMask out{};
        for (std::size_t i = 0; i < kPropMaskWords; ++i) {
            out.words[i] = words[i] & ~rhs.words[i];
        }
        return out;
    }

    constexpr explicit operator bool() const noexcept
    {
        std::uint64_t any = 0ULL;
        for (const auto w : words) {
            any |= w;
        }
        return any != 0ULL;
    }

    constexpr bool operator==(const PropertyMask &) const noexcept = default;
};

enum class StateTrigger : std::uint8_t {
    Hovered = 0,
    Pressed,
    Focused,
    FocusVisible,
    Dragging,
    Selected,
    Disabled,
    Count,
};

enum class A11yRole : std::uint8_t {
    None = 0,
    Window,
    Toolbar,
    Button,
    Tab,
    Textbox,
    List,
    ListItem,
    Toggle,
    Slider,
    Status,
    Dialog,
    Menu,
    MenuItem,
    Heading,
    Count,
};

enum class RegionPhase : std::uint8_t {
    Critical = 0,
    Deferred = 1,
};

enum class ImpactFlags : std::uint8_t {
    None = 0,
    PaintOnly = 1U << 0U,
    LocalLayout = 1U << 1U,
    FullLayout = 1U << 2U,
    InputGeometry = 1U << 3U,
    SemanticOnly = 1U << 4U,
};

constexpr ImpactFlags operator|(ImpactFlags lhs, ImpactFlags rhs) noexcept
{
    return static_cast<ImpactFlags>(static_cast<std::uint8_t>(lhs) |
                                    static_cast<std::uint8_t>(rhs));
}

constexpr ImpactFlags operator&(ImpactFlags lhs, ImpactFlags rhs) noexcept
{
    return static_cast<ImpactFlags>(static_cast<std::uint8_t>(lhs) &
                                    static_cast<std::uint8_t>(rhs));
}

constexpr bool HasImpact(ImpactFlags value, ImpactFlags flag) noexcept
{
    return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(flag)) != 0U;
}

enum class DirtyFlags : std::uint8_t {
    None = 0,
    Layout = 1U << 0U,
    Paint = 1U << 1U,
    Composite = 1U << 2U,
};

constexpr DirtyFlags operator|(DirtyFlags lhs, DirtyFlags rhs) noexcept
{
    return static_cast<DirtyFlags>(static_cast<std::uint8_t>(lhs) | static_cast<std::uint8_t>(rhs));
}

constexpr bool HasDirty(DirtyFlags value, DirtyFlags bit) noexcept
{
    return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(bit)) != 0U;
}

enum class Align : std::uint8_t {
    Start = 0,
    Center = 1,
    End = 2,
    Stretch = 3,
};

enum class Justify : std::uint8_t {
    Start = 0,
    Center = 1,
    End = 2,
    SpaceBetween = 3,
};

enum class Anchor : std::uint8_t {
    Fill = 0,
    Center = 1,
    Left = 2,
    Right = 3,
    Top = 4,
    Bottom = 5,
};

enum class PopupPlacement : std::uint8_t {
    Auto = 0,
    Below = 1,
    Above = 2,
    Left = 3,
    Right = 4,
    Center = 5,
    AtCursor = 6,
};

enum class PopupAnchorAlign : std::uint8_t {
    Start = 0,
    Center = 1,
    End = 2,
};

enum class PopupArrow : std::uint8_t {
    None = 0,
    Notch = 1,
};

enum class DismissPolicy : std::uint8_t {
    LightDismiss = 0,
    EscapeOnly = 1,
    Manual = 2,
};

enum class OverlayBackdrop : std::uint8_t {
    None = 0,
    Dim = 1,
    Blur = 2,
};

enum class EnumDomain : std::uint8_t {
    None = 0,
    Align,
    Justify,
    Anchor,
    Overflow,
    ImageFit,
    InputShape,
    A11yRole,
    ScrollPart,
    SliderPart,
    ShadowStyle,
    Icon,
    FontWeight,
    FontStyle,
    TextAlign,
    TextWrap,
    PopupPlacement,
    PopupAnchorAlign,
    PopupArrow,
    DismissPolicy,
    OverlayBackdrop,
    TextMotion,
};

struct EnumEntry {
    EnumDomain domain;
    std::string_view name;
    std::uint32_t value;
};

inline constexpr std::array<EnumEntry, 81> kEnumEntries = {{
    {EnumDomain::Align, "start", static_cast<std::uint32_t>(Align::Start)},
    {EnumDomain::Align, "center", static_cast<std::uint32_t>(Align::Center)},
    {EnumDomain::Align, "end", static_cast<std::uint32_t>(Align::End)},
    {EnumDomain::Align, "stretch", static_cast<std::uint32_t>(Align::Stretch)},
    {EnumDomain::Justify, "start", static_cast<std::uint32_t>(Justify::Start)},
    {EnumDomain::Justify, "center", static_cast<std::uint32_t>(Justify::Center)},
    {EnumDomain::Justify, "end", static_cast<std::uint32_t>(Justify::End)},
    {EnumDomain::Justify, "spaceBetween", static_cast<std::uint32_t>(Justify::SpaceBetween)},
    {EnumDomain::Anchor, "fill", static_cast<std::uint32_t>(Anchor::Fill)},
    {EnumDomain::Anchor, "center", static_cast<std::uint32_t>(Anchor::Center)},
    {EnumDomain::Anchor, "left", static_cast<std::uint32_t>(Anchor::Left)},
    {EnumDomain::Anchor, "right", static_cast<std::uint32_t>(Anchor::Right)},
    {EnumDomain::Anchor, "top", static_cast<std::uint32_t>(Anchor::Top)},
    {EnumDomain::Anchor, "bottom", static_cast<std::uint32_t>(Anchor::Bottom)},
    {EnumDomain::Overflow, "visible", 0},
    {EnumDomain::Overflow, "clip", 1},
    {EnumDomain::ImageFit, "fill", 0},
    {EnumDomain::ImageFit, "contain", 1},
    {EnumDomain::ImageFit, "cover", 2},
    {EnumDomain::InputShape, "visible", 0},
    {EnumDomain::InputShape, "bounds", 1},
    {EnumDomain::ScrollPart, "none", 0},
    {EnumDomain::ScrollPart, "track", 1},
    {EnumDomain::ScrollPart, "thumb", 2},
    {EnumDomain::SliderPart, "none", 0},
    {EnumDomain::SliderPart, "track", 1},
    {EnumDomain::SliderPart, "fill", 2},
    {EnumDomain::SliderPart, "thumb", 3},
    {EnumDomain::ShadowStyle, "normal", 0},
    {EnumDomain::ShadowStyle, "outer", 1},
    {EnumDomain::A11yRole, "window", static_cast<std::uint32_t>(A11yRole::Window)},
    {EnumDomain::A11yRole, "toolbar", static_cast<std::uint32_t>(A11yRole::Toolbar)},
    {EnumDomain::A11yRole, "button", static_cast<std::uint32_t>(A11yRole::Button)},
    {EnumDomain::A11yRole, "tab", static_cast<std::uint32_t>(A11yRole::Tab)},
    {EnumDomain::A11yRole, "textbox", static_cast<std::uint32_t>(A11yRole::Textbox)},
    {EnumDomain::A11yRole, "list", static_cast<std::uint32_t>(A11yRole::List)},
    {EnumDomain::A11yRole, "listitem", static_cast<std::uint32_t>(A11yRole::ListItem)},
    {EnumDomain::A11yRole, "toggle", static_cast<std::uint32_t>(A11yRole::Toggle)},
    {EnumDomain::A11yRole, "slider", static_cast<std::uint32_t>(A11yRole::Slider)},
    {EnumDomain::A11yRole, "status", static_cast<std::uint32_t>(A11yRole::Status)},
    {EnumDomain::A11yRole, "dialog", static_cast<std::uint32_t>(A11yRole::Dialog)},
    {EnumDomain::A11yRole, "menu", static_cast<std::uint32_t>(A11yRole::Menu)},
    {EnumDomain::A11yRole, "menuitem", static_cast<std::uint32_t>(A11yRole::MenuItem)},
    {EnumDomain::A11yRole, "heading", static_cast<std::uint32_t>(A11yRole::Heading)},
    {EnumDomain::FontWeight, "thin", 100},
    {EnumDomain::FontWeight, "light", 300},
    {EnumDomain::FontWeight, "regular", 400},
    {EnumDomain::FontWeight, "medium", 500},
    {EnumDomain::FontWeight, "semibold", 600},
    {EnumDomain::FontWeight, "bold", 700},
    {EnumDomain::FontWeight, "black", 900},
    {EnumDomain::FontStyle, "normal", 0},
    {EnumDomain::FontStyle, "italic", 1},
    {EnumDomain::FontStyle, "oblique", 2},
    {EnumDomain::TextAlign, "start", 0},
    {EnumDomain::TextAlign, "center", 1},
    {EnumDomain::TextAlign, "end", 2},
    {EnumDomain::TextWrap, "none", 0},
    {EnumDomain::TextWrap, "word", 1},
    {EnumDomain::TextWrap, "anywhere", 2},
    {EnumDomain::PopupPlacement, "auto", static_cast<std::uint32_t>(PopupPlacement::Auto)},
    {EnumDomain::PopupPlacement, "below", static_cast<std::uint32_t>(PopupPlacement::Below)},
    {EnumDomain::PopupPlacement, "above", static_cast<std::uint32_t>(PopupPlacement::Above)},
    {EnumDomain::PopupPlacement, "left", static_cast<std::uint32_t>(PopupPlacement::Left)},
    {EnumDomain::PopupPlacement, "right", static_cast<std::uint32_t>(PopupPlacement::Right)},
    {EnumDomain::PopupPlacement, "center", static_cast<std::uint32_t>(PopupPlacement::Center)},
    {EnumDomain::PopupPlacement, "atCursor", static_cast<std::uint32_t>(PopupPlacement::AtCursor)},
    {EnumDomain::PopupAnchorAlign, "start", static_cast<std::uint32_t>(PopupAnchorAlign::Start)},
    {EnumDomain::PopupAnchorAlign, "center", static_cast<std::uint32_t>(PopupAnchorAlign::Center)},
    {EnumDomain::PopupAnchorAlign, "end", static_cast<std::uint32_t>(PopupAnchorAlign::End)},
    {EnumDomain::PopupArrow, "none", static_cast<std::uint32_t>(PopupArrow::None)},
    {EnumDomain::PopupArrow, "notch", static_cast<std::uint32_t>(PopupArrow::Notch)},
    {EnumDomain::DismissPolicy, "lightDismiss",
     static_cast<std::uint32_t>(DismissPolicy::LightDismiss)},
    {EnumDomain::DismissPolicy, "escapeOnly",
     static_cast<std::uint32_t>(DismissPolicy::EscapeOnly)},
    {EnumDomain::DismissPolicy, "manual", static_cast<std::uint32_t>(DismissPolicy::Manual)},
    {EnumDomain::OverlayBackdrop, "none", static_cast<std::uint32_t>(OverlayBackdrop::None)},
    {EnumDomain::OverlayBackdrop, "dim", static_cast<std::uint32_t>(OverlayBackdrop::Dim)},
    {EnumDomain::OverlayBackdrop, "blur", static_cast<std::uint32_t>(OverlayBackdrop::Blur)},
    {EnumDomain::TextMotion, "none", 0},
    {EnumDomain::TextMotion, "numericRoll", 1},
    {EnumDomain::TextMotion, "crossSlide", 2},
}};

constexpr std::optional<std::uint32_t> ResolveEnumValue(EnumDomain domain,
                                                        std::string_view name) noexcept
{
    for (const auto &entry : kEnumEntries) {
        if (entry.domain == domain && entry.name == name) {
            return entry.value;
        }
    }
    return std::nullopt;
}

constexpr std::optional<std::string_view> ResolveEnumName(EnumDomain domain,
                                                          std::uint32_t value) noexcept
{
    for (const auto &entry : kEnumEntries) {
        if (entry.domain == domain && entry.value == value) {
            return entry.name;
        }
    }
    return std::nullopt;
}

} // namespace prism::ui
