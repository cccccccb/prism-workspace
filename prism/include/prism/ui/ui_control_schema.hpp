#pragma once

#include "prism/ui/ui_prop_schema.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace prism::ui {

enum class LayoutRole : std::uint8_t {
    Leaf = 0,
    Box,
    Row,
    Column,
    Grid,
    Scroll,
};

enum class CachePolicy : std::uint8_t {
    Pure = 0,
    NoCache,
    ControlFlow,
};

enum class ControlFlags : std::uint32_t {
    None = 0,
    ScenePrimitive = 1U << 0U,
    LumenDsl = 1U << 1U,
    AllowsChildren = 1U << 2U,
    Interactive = 1U << 3U,
    TextInput = 1U << 4U,
    Popup = 1U << 5U,
    Floating = 1U << 6U,
    MenuRow = 1U << 7U,
    ChoiceGroup = 1U << 8U,
    ChoiceOption = 1U << 9U,
    ControlTarget = 1U << 10U,
    InteractionOwner = 1U << 11U,
    SupportsContour = 1U << 12U,
};

constexpr ControlFlags operator|(ControlFlags lhs, ControlFlags rhs) noexcept
{
    return static_cast<ControlFlags>(static_cast<std::uint32_t>(lhs) |
                                     static_cast<std::uint32_t>(rhs));
}

constexpr bool HasFlag(ControlFlags value, ControlFlags flag) noexcept
{
    return (static_cast<std::uint32_t>(value) & static_cast<std::uint32_t>(flag)) != 0U;
}

namespace prop_groups {

constexpr PropertyMask SizeProps() noexcept
{
    return PropertyMask::Bit(PropId::Width) | PropertyMask::Bit(PropId::Height) |
           PropertyMask::Bit(PropId::FitWidth) | PropertyMask::Bit(PropId::FitHeight) |
           PropertyMask::Bit(PropId::MinWidth) | PropertyMask::Bit(PropId::MaxWidth) |
           PropertyMask::Bit(PropId::MinHeight) | PropertyMask::Bit(PropId::MaxHeight) |
           PropertyMask::Bit(PropId::X) | PropertyMask::Bit(PropId::Y) |
           PropertyMask::Bit(PropId::Flex) | PropertyMask::Bit(PropId::Inset) |
           PropertyMask::Bit(PropId::Anchor) | PropertyMask::Bit(PropId::Visible) |
           PropertyMask::Bit(PropId::Enabled) | PropertyMask::Bit(PropId::MinViewportWidth) |
           PropertyMask::Bit(PropId::MaxViewportWidth) |
           PropertyMask::Bit(PropId::MinViewportHeight) |
           PropertyMask::Bit(PropId::MaxViewportHeight) | PropertyMask::Bit(PropId::SurfaceAnchor);
}

constexpr PropertyMask EffectsProps() noexcept
{
    return PropertyMask::Bit(PropId::BorderWidth) | PropertyMask::Bit(PropId::BorderColor) |
           PropertyMask::Bit(PropId::ShadowBlur) | PropertyMask::Bit(PropId::ShadowX) |
           PropertyMask::Bit(PropId::ShadowY) | PropertyMask::Bit(PropId::ShadowSpread) |
           PropertyMask::Bit(PropId::ShadowStyle) | PropertyMask::Bit(PropId::ShadowColor) |
           PropertyMask::Bit(PropId::InnerShadowBlur) |
           PropertyMask::Bit(PropId::InnerShadowColor) | PropertyMask::Bit(PropId::BackdropBlur) |
           PropertyMask::Bit(PropId::Material) | PropertyMask::Bit(PropId::InputShape) |
           PropertyMask::Bit(PropId::InnerShadowY);
}

constexpr PropertyMask ContainerProps() noexcept
{
    return SizeProps() | EffectsProps() | PropertyMask::Bit(PropId::Spacing) |
           PropertyMask::Bit(PropId::Background) | PropertyMask::Bit(PropId::Padding) |
           PropertyMask::Bit(PropId::CornerRadius) | PropertyMask::Bit(PropId::Clip) |
           PropertyMask::Bit(PropId::PaddingX) | PropertyMask::Bit(PropId::PaddingY) |
           PropertyMask::Bit(PropId::Align) | PropertyMask::Bit(PropId::Justify) |
           PropertyMask::Bit(PropId::Overflow) | PropertyMask::Bit(PropId::OnHover) |
           PropertyMask::Bit(PropId::OnHoverLeave);
}

constexpr PropertyMask VisualProps() noexcept
{
    const PropertyMask excluded = PropertyMask::Bit(PropId::Material) |
                                  PropertyMask::Bit(PropId::BackdropBlur) |
                                  PropertyMask::Bit(PropId::InputShape);
    return (ContainerProps() - excluded) | PropertyMask::Bit(PropId::TranslateX) |
           PropertyMask::Bit(PropId::TranslateY) | PropertyMask::Bit(PropId::ScaleX) |
           PropertyMask::Bit(PropId::ScaleY) | PropertyMask::Bit(PropId::OriginX) |
           PropertyMask::Bit(PropId::OriginY) | PropertyMask::Bit(PropId::Opacity) |
           PropertyMask::Bit(PropId::SliderPart) | PropertyMask::Bit(PropId::ScrollPart);
}

constexpr PropertyMask ScrollViewProps() noexcept
{
    const PropertyMask excluded =
        PropertyMask::Bit(PropId::Padding) | PropertyMask::Bit(PropId::PaddingX) |
        PropertyMask::Bit(PropId::PaddingY) | PropertyMask::Bit(PropId::Spacing) |
        PropertyMask::Bit(PropId::Align) | PropertyMask::Bit(PropId::Justify) |
        PropertyMask::Bit(PropId::Clip) | PropertyMask::Bit(PropId::Overflow);
    return (ContainerProps() - excluded) | PropertyMask::Bit(PropId::ScrollSpeed);
}

constexpr PropertyMask OverlayProps() noexcept
{
    return PropertyMask::Bit(PropId::PopupFor) | PropertyMask::Bit(PropId::Placement) |
           PropertyMask::Bit(PropId::AnchorAlign) | PropertyMask::Bit(PropId::Gap) |
           PropertyMask::Bit(PropId::Arrow) | PropertyMask::Bit(PropId::DismissPolicy) |
           PropertyMask::Bit(PropId::Backdrop);
}

constexpr PropertyMask TypographyProps() noexcept
{
    return PropertyMask::Bit(PropId::Font) | PropertyMask::Bit(PropId::LineHeight) |
           PropertyMask::Bit(PropId::FontFamily) | PropertyMask::Bit(PropId::FontWeight) |
           PropertyMask::Bit(PropId::FontStyle) | PropertyMask::Bit(PropId::LetterSpacing);
}

constexpr PropertyMask TextEditorProps() noexcept
{
    return ContainerProps() | TypographyProps() | PropertyMask::Bit(PropId::Text) |
           PropertyMask::Bit(PropId::Placeholder) | PropertyMask::Bit(PropId::PlaceholderColor) |
           PropertyMask::Bit(PropId::Action) | PropertyMask::Bit(PropId::OnEdit) |
           PropertyMask::Bit(PropId::OnCommit) | PropertyMask::Bit(PropId::Foreground) |
           PropertyMask::Bit(PropId::TextWrap);
}

} // namespace prop_groups

struct ControlMeta {
    ControlKind kind{ControlKind::Card};
    std::string_view dsl_name;
    std::optional<PropId> positional_prop;
    A11yRole default_role{A11yRole::None};
    LayoutRole layout_role{LayoutRole::Leaf};
    CachePolicy cache_policy{CachePolicy::Pure};
    ControlFlags flags{ControlFlags::None};
    double default_spacing{0.0};
    std::uint16_t base_draw_estimate{0};
    std::uint64_t catalog_symbol_id{0};
    PropertyMask allowed_properties{};

    constexpr bool Has(ControlFlags flag) const noexcept
    {
        return HasFlag(flags, flag);
    }
};

namespace ctrl_flags {
inline constexpr ControlFlags kPrimDsl = ControlFlags::ScenePrimitive | ControlFlags::LumenDsl;
inline constexpr ControlFlags kContainer = kPrimDsl | ControlFlags::AllowsChildren;
inline constexpr ControlFlags kInteractiveContainer = kContainer | ControlFlags::Interactive;
inline constexpr ControlFlags kControlTarget =
    ControlFlags::ControlTarget | ControlFlags::InteractionOwner;
inline constexpr ControlFlags kChoiceOption =
    kInteractiveContainer | ControlFlags::ChoiceOption | kControlTarget;
inline constexpr ControlFlags kMenuRow =
    kContainer | ControlFlags::MenuRow | ControlFlags::InteractionOwner;
} // namespace ctrl_flags

inline constexpr std::array<ControlMeta, kControlCount> kControlMetas = {{
    {ControlKind::Card, "Card", std::nullopt, A11yRole::None, LayoutRole::Box, CachePolicy::Pure,
     ctrl_flags::kContainer | ControlFlags::SupportsContour, 8.0, 1, 110,
     prop_groups::ContainerProps()},
    {ControlKind::VStack, "VStack", std::nullopt, A11yRole::None, LayoutRole::Column,
     CachePolicy::Pure, ctrl_flags::kContainer | ControlFlags::SupportsContour, 8.0, 0, 109,
     prop_groups::ContainerProps()},
    {ControlKind::HStack, "HStack", std::nullopt, A11yRole::None, LayoutRole::Row,
     CachePolicy::Pure, ctrl_flags::kContainer | ControlFlags::SupportsContour, 8.0, 0, 108,
     prop_groups::ContainerProps()},
    {ControlKind::Grid, "Grid", std::nullopt, A11yRole::None, LayoutRole::Grid, CachePolicy::Pure,
     ctrl_flags::kContainer | ControlFlags::SupportsContour, 8.0, 0, 129,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Columns) |
         PropertyMask::Bit(PropId::RowHeight)},
    {ControlKind::Text, "Text", PropId::Text, A11yRole::None, LayoutRole::Leaf, CachePolicy::Pure,
     ctrl_flags::kPrimDsl, 0.0, 1, 113,
     prop_groups::SizeProps() | prop_groups::TypographyProps() | PropertyMask::Bit(PropId::Text) |
         PropertyMask::Bit(PropId::Foreground) | PropertyMask::Bit(PropId::Background) |
         PropertyMask::Bit(PropId::Clip) | PropertyMask::Bit(PropId::Overflow) |
         PropertyMask::Bit(PropId::TextAlign) | PropertyMask::Bit(PropId::TextWrap) |
         PropertyMask::Bit(PropId::MaxLines) | PropertyMask::Bit(PropId::Ellipsis) |
         PropertyMask::Bit(PropId::TextMotion)},
    {ControlKind::Image, "Image", PropId::Source, A11yRole::None, LayoutRole::Leaf,
     CachePolicy::Pure, ctrl_flags::kPrimDsl, 0.0, 1, 115,
     prop_groups::SizeProps() | PropertyMask::Bit(PropId::Source) |
         PropertyMask::Bit(PropId::Clip) | PropertyMask::Bit(PropId::CornerRadius) |
         PropertyMask::Bit(PropId::ImageFit)},
    {ControlKind::Icon, "Icon", PropId::Icon, A11yRole::None, LayoutRole::Leaf, CachePolicy::Pure,
     ctrl_flags::kPrimDsl, 0.0, 1, 116,
     prop_groups::SizeProps() | PropertyMask::Bit(PropId::Icon) |
         PropertyMask::Bit(PropId::Foreground)},
    {ControlKind::IconButton, "IconButton", PropId::Icon, A11yRole::Button, LayoutRole::Leaf,
     CachePolicy::Pure, ctrl_flags::kPrimDsl | ControlFlags::Interactive, 0.0, 2, 117,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Icon) |
         PropertyMask::Bit(PropId::Foreground) | PropertyMask::Bit(PropId::Action)},
    {ControlKind::Progress, "Progress", PropId::Value, A11yRole::None, LayoutRole::Leaf,
     CachePolicy::Pure, ctrl_flags::kPrimDsl, 0.0, 2, 119,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Value) |
         PropertyMask::Bit(PropId::Foreground)},
    {ControlKind::Toggle, "Toggle", PropId::Checked, A11yRole::Toggle, LayoutRole::Leaf,
     CachePolicy::Pure, ctrl_flags::kPrimDsl | ControlFlags::Interactive, 0.0, 2, 120,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Checked) |
         PropertyMask::Bit(PropId::Foreground) | PropertyMask::Bit(PropId::Action)},
    {ControlKind::Checkbox, "Checkbox", PropId::Checked, A11yRole::Toggle, LayoutRole::Box,
     CachePolicy::Pure, ctrl_flags::kInteractiveContainer | ctrl_flags::kControlTarget, 0.0, 2, 125,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Checked) |
         PropertyMask::Bit(PropId::Action)},
    {ControlKind::RadioGroup, "RadioGroup", std::nullopt, A11yRole::List, LayoutRole::Column,
     CachePolicy::Pure, ctrl_flags::kContainer | ControlFlags::ChoiceGroup, 8.0, 0, 121,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::SelectedKey) |
         PropertyMask::Bit(PropId::Action)},
    {ControlKind::Radio, "Radio", PropId::OptionKey, A11yRole::ListItem, LayoutRole::Box,
     CachePolicy::Pure, ctrl_flags::kChoiceOption, 0.0, 2, 123,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::OptionKey)},
    {ControlKind::SegmentGroup, "SegmentGroup", std::nullopt, A11yRole::Toolbar, LayoutRole::Row,
     CachePolicy::Pure, ctrl_flags::kContainer | ControlFlags::ChoiceGroup, 0.0, 1, 122,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::SelectedKey) |
         PropertyMask::Bit(PropId::Action)},
    {ControlKind::Segment, "Segment", PropId::OptionKey, A11yRole::Tab, LayoutRole::Box,
     CachePolicy::Pure, ctrl_flags::kChoiceOption, 0.0, 2, 124,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::OptionKey)},
    {ControlKind::Slider, "Slider", PropId::Value, A11yRole::Slider, LayoutRole::Box,
     CachePolicy::Pure, ctrl_flags::kInteractiveContainer | ctrl_flags::kControlTarget, 0.0, 3, 107,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Value) |
         PropertyMask::Bit(PropId::Minimum) | PropertyMask::Bit(PropId::Maximum) |
         PropertyMask::Bit(PropId::Step) | PropertyMask::Bit(PropId::Action) |
         PropertyMask::Bit(PropId::OnChange) | PropertyMask::Bit(PropId::OnCommit)},
    {ControlKind::Separator, "Separator", std::nullopt, A11yRole::None, LayoutRole::Leaf,
     CachePolicy::Pure, ctrl_flags::kPrimDsl, 0.0, 1, 118,
     prop_groups::SizeProps() | PropertyMask::Bit(PropId::Background)},
    {ControlKind::InteractionTarget, "InteractionTarget", std::nullopt, A11yRole::Button,
     LayoutRole::Box, CachePolicy::Pure,
     ctrl_flags::kInteractiveContainer | ControlFlags::InteractionOwner |
         ControlFlags::SupportsContour,
     0.0, 0, 126,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Action) |
         PropertyMask::Bit(PropId::OnHover)},
    {ControlKind::Visual, "Visual", std::nullopt, A11yRole::None, LayoutRole::Box,
     CachePolicy::Pure, ctrl_flags::kContainer | ControlFlags::SupportsContour, 0.0, 1, 127,
     prop_groups::VisualProps()},
    {ControlKind::TextField, "TextField", PropId::Text, A11yRole::Textbox, LayoutRole::Leaf,
     CachePolicy::NoCache,
     ctrl_flags::kPrimDsl | ControlFlags::Interactive | ControlFlags::TextInput, 0.0, 2, 111,
     prop_groups::TextEditorProps()},
    {ControlKind::TextArea, "TextArea", PropId::Text, A11yRole::Textbox, LayoutRole::Leaf,
     CachePolicy::NoCache,
     ctrl_flags::kPrimDsl | ControlFlags::Interactive | ControlFlags::TextInput, 0.0, 2, 112,
     prop_groups::TextEditorProps()},
    {ControlKind::ScrollView, "ScrollView", std::nullopt, A11yRole::None, LayoutRole::Scroll,
     CachePolicy::Pure, ctrl_flags::kContainer, 0.0, 1, 106, prop_groups::ScrollViewProps()},
    {ControlKind::Popup, "Popup", PropId::PopupFor, A11yRole::Dialog, LayoutRole::Box,
     CachePolicy::Pure,
     ctrl_flags::kContainer | ControlFlags::Popup | ControlFlags::Floating |
         ControlFlags::SupportsContour,
     0.0, 2, 105, prop_groups::ContainerProps() | prop_groups::OverlayProps()},
    {ControlKind::Menu, "Menu", PropId::PopupFor, A11yRole::Menu, LayoutRole::Box,
     CachePolicy::Pure,
     ctrl_flags::kContainer | ControlFlags::Popup | ControlFlags::Floating |
         ControlFlags::SupportsContour,
     0.0, 2, 102, prop_groups::ContainerProps() | prop_groups::OverlayProps()},
    {ControlKind::MenuItem, "MenuItem", PropId::Text, A11yRole::MenuItem, LayoutRole::Box,
     CachePolicy::Pure,
     ctrl_flags::kMenuRow | ControlFlags::Interactive | ControlFlags::SupportsContour, 0.0, 2, 103,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::Action)},
    {ControlKind::MenuBack, "MenuBack", PropId::Text, A11yRole::MenuItem, LayoutRole::Box,
     CachePolicy::Pure,
     ctrl_flags::kMenuRow | ControlFlags::Interactive | ControlFlags::SupportsContour, 0.0, 2, 104,
     prop_groups::ContainerProps()},
    {ControlKind::Tooltip, "Tooltip", PropId::Tooltip, A11yRole::None, LayoutRole::Box,
     CachePolicy::Pure, ctrl_flags::kContainer | ControlFlags::Floating, 0.0, 2, 101,
     prop_groups::ContainerProps() | PropertyMask::Bit(PropId::TooltipFor) |
         PropertyMask::Bit(PropId::TooltipDelayMs)},
    {ControlKind::VideoSurface, "VideoSurface", PropId::StreamId, A11yRole::None, LayoutRole::Leaf,
     CachePolicy::NoCache, ctrl_flags::kPrimDsl, 0.0, 0, 130,
     prop_groups::SizeProps() | PropertyMask::Bit(PropId::StreamId) |
         PropertyMask::Bit(PropId::ImageFit) | PropertyMask::Bit(PropId::CornerRadius) |
         PropertyMask::Bit(PropId::Clip)},
    {ControlKind::Slot, "Slot", PropId::SlotTarget, A11yRole::None, LayoutRole::Box,
     CachePolicy::Pure, ControlFlags::LumenDsl | ControlFlags::AllowsChildren, 8.0, 0, 0,
     prop_groups::ContainerProps()},
    {ControlKind::Conditional, "Conditional", std::nullopt, A11yRole::None, LayoutRole::Box,
     CachePolicy::ControlFlow, ControlFlags::None, 0.0, 0, 0, PropertyMask{}},
    {ControlKind::KeyedList, "KeyedList", std::nullopt, A11yRole::None, LayoutRole::Box,
     CachePolicy::ControlFlow, ControlFlags::None, 0.0, 0, 0, PropertyMask{}},
}};

constexpr const ControlMeta &MetaOf(ControlKind kind) noexcept
{
    return kControlMetas[static_cast<std::size_t>(kind)];
}

constexpr const ControlMeta *FindControlMetaByDslName(std::string_view name) noexcept
{
    for (const auto &meta : kControlMetas) {
        if (meta.Has(ControlFlags::LumenDsl) && meta.dsl_name == name) {
            return &meta;
        }
    }
    return nullptr;
}

constexpr bool IsScenePrimitive(ControlKind kind) noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    return idx < kControlCount && kControlMetas[idx].Has(ControlFlags::ScenePrimitive);
}

constexpr bool IsPopupKind(ControlKind kind) noexcept
{
    return IsScenePrimitive(kind) && MetaOf(kind).Has(ControlFlags::Popup);
}

constexpr bool IsFloatingKind(ControlKind kind) noexcept
{
    return IsScenePrimitive(kind) && MetaOf(kind).Has(ControlFlags::Floating);
}

constexpr bool IsMenuRow(ControlKind kind) noexcept
{
    return IsScenePrimitive(kind) && MetaOf(kind).Has(ControlFlags::MenuRow);
}

constexpr bool IsChoiceGroup(ControlKind kind) noexcept
{
    return IsScenePrimitive(kind) && MetaOf(kind).Has(ControlFlags::ChoiceGroup);
}

constexpr bool IsChoiceOption(ControlKind kind) noexcept
{
    return IsScenePrimitive(kind) && MetaOf(kind).Has(ControlFlags::ChoiceOption);
}

constexpr bool IsControlTarget(ControlKind kind) noexcept
{
    return IsScenePrimitive(kind) && MetaOf(kind).Has(ControlFlags::ControlTarget);
}

constexpr bool IsInteractionOwner(ControlKind kind) noexcept
{
    return IsScenePrimitive(kind) && MetaOf(kind).Has(ControlFlags::InteractionOwner);
}

} // namespace prism::ui
