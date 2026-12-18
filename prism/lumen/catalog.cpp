#include "catalog_p.hpp"

#include <array>

namespace prism::lumen {

namespace {

using ir::A11yRole;
using ir::ControlKind;
using ir::ImpactFlags;
using ir::PropId;
using ir::StateTrigger;
using ir::ValueType;

constexpr std::array<ControlDescriptor, 29> kControls = {{
    {"Card", ControlKind::Card, std::nullopt, A11yRole::None, false, false, 1},
    {"VStack", ControlKind::VStack, std::nullopt, A11yRole::None, false, false, 0},
    {"HStack", ControlKind::HStack, std::nullopt, A11yRole::None, false, false, 0},
    {"Grid", ControlKind::Grid, std::nullopt, A11yRole::None, false, false, 0},
    {"Text", ControlKind::Text, PropId::Text, A11yRole::None, false, false, 1},
    {"Image", ControlKind::Image, PropId::Source, A11yRole::None, false, false, 1},
    {"Icon", ControlKind::Icon, PropId::Icon, A11yRole::None, false, false, 1},
    {"IconButton", ControlKind::IconButton, PropId::Icon, A11yRole::Button, true, false, 2},
    {"Progress", ControlKind::Progress, PropId::Value, A11yRole::None, false, false, 2},
    {"Toggle", ControlKind::Toggle, PropId::Checked, A11yRole::Toggle, true, false, 2},
    {"Checkbox", ControlKind::Checkbox, PropId::Checked, A11yRole::Toggle, true, false, 2},
    {"RadioGroup", ControlKind::RadioGroup, std::nullopt, A11yRole::List, false, false, 0},
    {"Radio", ControlKind::Radio, PropId::OptionKey, A11yRole::ListItem, true, false, 2},
    {"SegmentGroup", ControlKind::SegmentGroup, std::nullopt, A11yRole::Toolbar, false, false, 1},
    {"Segment", ControlKind::Segment, PropId::OptionKey, A11yRole::Tab, true, false, 2},
    {"Slider", ControlKind::Slider, PropId::Value, A11yRole::Slider, true, false, 3},
    {"Separator", ControlKind::Separator, std::nullopt, A11yRole::None, false, false, 1},
    {"InteractionTarget", ControlKind::InteractionTarget, std::nullopt, A11yRole::Button, true,
     false, 0},
    {"Visual", ControlKind::Visual, std::nullopt, A11yRole::None, false, false, 1},
    {"TextField", ControlKind::TextField, PropId::Text, A11yRole::Textbox, true, true, 2},
    {"TextArea", ControlKind::TextArea, PropId::Text, A11yRole::Textbox, true, true, 2},
    {"ScrollView", ControlKind::ScrollView, std::nullopt, A11yRole::None, false, false, 1},
    {"Popup", ControlKind::Popup, PropId::PopupFor, A11yRole::Dialog, false, false, 2},
    {"Menu", ControlKind::Menu, PropId::PopupFor, A11yRole::Menu, false, false, 2},
    {"MenuItem", ControlKind::MenuItem, PropId::Text, A11yRole::MenuItem, true, false, 2},
    {"MenuBack", ControlKind::MenuBack, PropId::Text, A11yRole::MenuItem, true, false, 2},
    {"Tooltip", ControlKind::Tooltip, PropId::Tooltip, A11yRole::None, false, false, 2},
    {"VideoSurface", ControlKind::VideoSurface, PropId::StreamId, A11yRole::None, false, false, 0},
    {"Slot", ControlKind::Slot, PropId::SlotTarget, A11yRole::None, false, false, 0},
}};

constexpr std::array<PropDescriptor, 70> kProps = {{
    {"width", PropId::Width, ValueType::Number, EnumDomain::None, ImpactFlags::FullLayout, false},
    {"height", PropId::Height, ValueType::Number, EnumDomain::None, ImpactFlags::FullLayout, false},
    {"flex", PropId::Flex, ValueType::Number, EnumDomain::None, ImpactFlags::FullLayout, false},
    {"spacing", PropId::Spacing, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout,
     false},
    {"padding", PropId::Padding, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout,
     false},
    {"paddingX", PropId::PaddingX, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout,
     false},
    {"paddingY", PropId::PaddingY, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout,
     false},
    {"inset", PropId::Inset, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout, false},
    {"columns", PropId::Columns, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout,
     false},
    {"rowHeight", PropId::RowHeight, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout,
     false},
    {"cornerRadius", PropId::CornerRadius, ValueType::Number, EnumDomain::None,
     ImpactFlags::PaintOnly, true},
    {"clip", PropId::Clip, ValueType::Bool, EnumDomain::None, ImpactFlags::PaintOnly, false},
    {"align", PropId::Align, ValueType::Enum, EnumDomain::Align, ImpactFlags::LocalLayout, false},
    {"justify", PropId::Justify, ValueType::Enum, EnumDomain::Justify, ImpactFlags::LocalLayout,
     false},
    {"anchor", PropId::Anchor, ValueType::Enum, EnumDomain::Anchor, ImpactFlags::LocalLayout,
     false},
    {"overflow", PropId::Overflow, ValueType::Enum, EnumDomain::Overflow, ImpactFlags::PaintOnly,
     false},
    {"background", PropId::Background, ValueType::Color, EnumDomain::None, ImpactFlags::PaintOnly,
     true},
    {"foreground", PropId::Foreground, ValueType::Color, EnumDomain::None, ImpactFlags::PaintOnly,
     true},
    {"borderWidth", PropId::BorderWidth, ValueType::Number, EnumDomain::None,
     ImpactFlags::PaintOnly, true},
    {"borderColor", PropId::BorderColor, ValueType::Color, EnumDomain::None, ImpactFlags::PaintOnly,
     true},
    {"shadowBlur", PropId::ShadowBlur, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"shadowY", PropId::ShadowY, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"shadowColor", PropId::ShadowColor, ValueType::Color, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"innerShadowBlur", PropId::InnerShadowBlur, ValueType::Number, EnumDomain::None,
     ImpactFlags::PaintOnly, false},
    {"innerShadowY", PropId::InnerShadowY, ValueType::Number, EnumDomain::None,
     ImpactFlags::PaintOnly, false},
    {"innerShadowColor", PropId::InnerShadowColor, ValueType::Color, EnumDomain::None,
     ImpactFlags::PaintOnly, false},
    {"backdropBlur", PropId::BackdropBlur, ValueType::Number, EnumDomain::None,
     ImpactFlags::PaintOnly, false},
    {"material", PropId::Material, ValueType::String, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"inputShape", PropId::InputShape, ValueType::Enum, EnumDomain::InputShape,
     ImpactFlags::InputGeometry, false},
    {"font", PropId::Font, ValueType::Number, EnumDomain::None, ImpactFlags::LocalLayout, false},
    {"lineHeight", PropId::LineHeight, ValueType::Number, EnumDomain::None,
     ImpactFlags::LocalLayout, false},
    {"text", PropId::Text, ValueType::String, EnumDomain::None, ImpactFlags::LocalLayout, false},
    {"icon", PropId::Icon, ValueType::Icon, EnumDomain::Icon, ImpactFlags::PaintOnly, false},
    {"src", PropId::Source, ValueType::Asset, EnumDomain::None, ImpactFlags::PaintOnly, false},
    {"stream", PropId::StreamId, ValueType::String, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"fit", PropId::ImageFit, ValueType::Enum, EnumDomain::ImageFit, ImpactFlags::PaintOnly, false},
    {"value", PropId::Value, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly, false},
    {"checked", PropId::Checked, ValueType::Bool, EnumDomain::None, ImpactFlags::PaintOnly, false},
    {"visible", PropId::Visible, ValueType::Bool, EnumDomain::None,
     ImpactFlags::FullLayout | ImpactFlags::InputGeometry, false},
    {"enabled", PropId::Enabled, ValueType::Bool, EnumDomain::None,
     ImpactFlags::PaintOnly | ImpactFlags::InputGeometry, false},
    {"selectedKey", PropId::SelectedKey, ValueType::String, EnumDomain::None,
     ImpactFlags::PaintOnly | ImpactFlags::InputGeometry, false},
    {"optionKey", PropId::OptionKey, ValueType::String, EnumDomain::None,
     ImpactFlags::InputGeometry, false},
    {"minimum", PropId::Minimum, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"maximum", PropId::Maximum, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"step", PropId::Step, ValueType::Number, EnumDomain::None, ImpactFlags::InputGeometry, false},
    {"sliderPart", PropId::SliderPart, ValueType::Enum, EnumDomain::SliderPart,
     ImpactFlags::PaintOnly, false},
    {"scrollSpeed", PropId::ScrollSpeed, ValueType::Number, EnumDomain::None,
     ImpactFlags::InputGeometry, false},
    {"scrollPart", PropId::ScrollPart, ValueType::Enum, EnumDomain::ScrollPart,
     ImpactFlags::PaintOnly, false},
    {"opacity", PropId::Opacity, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly, true},
    {"translateX", PropId::TranslateX, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     true},
    {"translateY", PropId::TranslateY, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     true},
    {"scaleX", PropId::ScaleX, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly, true},
    {"scaleY", PropId::ScaleY, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly, true},
    {"originX", PropId::OriginX, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"originY", PropId::OriginY, ValueType::Number, EnumDomain::None, ImpactFlags::PaintOnly,
     false},
    {"action", PropId::Action, ValueType::ActionRef, EnumDomain::None, ImpactFlags::InputGeometry,
     false},
    {"onClick", PropId::Action, ValueType::ActionRef, EnumDomain::None, ImpactFlags::InputGeometry,
     false},
    {"onEdit", PropId::OnEdit, ValueType::ActionRef, EnumDomain::None, ImpactFlags::InputGeometry,
     false},
    {"onChange", PropId::OnChange, ValueType::ActionRef, EnumDomain::None,
     ImpactFlags::InputGeometry, false},
    {"onCommit", PropId::OnCommit, ValueType::ActionRef, EnumDomain::None,
     ImpactFlags::InputGeometry, false},
    {"tooltip", PropId::Tooltip, ValueType::String, EnumDomain::None, ImpactFlags::SemanticOnly,
     false},
    {"tooltipDelayMs", PropId::TooltipDelayMs, ValueType::Number, EnumDomain::None,
     ImpactFlags::None, false},
    {"for", PropId::PopupFor, ValueType::String, EnumDomain::None, ImpactFlags::FullLayout, false},
    {"gestureAction", PropId::GestureAction, ValueType::String, EnumDomain::None,
     ImpactFlags::InputGeometry, false},
    {"gestureThreshold", PropId::GestureThreshold, ValueType::Number, EnumDomain::None,
     ImpactFlags::InputGeometry, false},
    {"a11y.role", PropId::A11yRole, ValueType::Enum, EnumDomain::A11yRole,
     ImpactFlags::SemanticOnly, false},
    {"a11y.label", PropId::A11yLabel, ValueType::String, EnumDomain::None,
     ImpactFlags::SemanticOnly, false},
    {"a11y.value", PropId::A11yValue, ValueType::String, EnumDomain::None,
     ImpactFlags::SemanticOnly, false},
    {"a11y.selected", PropId::A11ySelected, ValueType::Bool, EnumDomain::None,
     ImpactFlags::SemanticOnly, false},
    {"a11y.expose", PropId::A11yExpose, ValueType::Bool, EnumDomain::None,
     ImpactFlags::SemanticOnly, false},
}};

struct EnumEntry {
    EnumDomain domain;
    std::string_view name;
    std::uint32_t value;
};

constexpr std::array<EnumEntry, 42> kEnumEntries = {{
    {EnumDomain::Align, "start", 0},
    {EnumDomain::Align, "center", 1},
    {EnumDomain::Align, "end", 2},
    {EnumDomain::Align, "stretch", 3},
    {EnumDomain::Justify, "start", 0},
    {EnumDomain::Justify, "center", 1},
    {EnumDomain::Justify, "end", 2},
    {EnumDomain::Justify, "spaceBetween", 3},
    {EnumDomain::Anchor, "fill", 0},
    {EnumDomain::Anchor, "center", 1},
    {EnumDomain::Anchor, "left", 2},
    {EnumDomain::Anchor, "right", 3},
    {EnumDomain::Anchor, "top", 4},
    {EnumDomain::Anchor, "bottom", 5},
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
}};

constexpr std::array<std::pair<std::string_view, StateTrigger>, 7> kStateTriggers = {{
    {"hovered", StateTrigger::Hovered},
    {"pressed", StateTrigger::Pressed},
    {"focused", StateTrigger::Focused},
    {"focusVisible", StateTrigger::FocusVisible},
    {"dragging", StateTrigger::Dragging},
    {"selected", StateTrigger::Selected},
    {"disabled", StateTrigger::Disabled},
}};

constexpr std::array<std::pair<std::string_view, ir::RegionPhase>, 2> kRegionPhases = {{
    {"critical", ir::RegionPhase::Critical},
    {"deferred", ir::RegionPhase::Deferred},
}};

constexpr std::array<std::pair<std::string_view, ViewportField>, 2> kViewportFields = {{
    {"width", ViewportField::Width},
    {"height", ViewportField::Height},
}};

constexpr std::array<std::pair<std::string_view, FocusRingProp>, 4> kFocusRingProps = {{
    {"cornerRadius", FocusRingProp::CornerRadius},
    {"borderWidth", FocusRingProp::BorderWidth},
    {"borderColor", FocusRingProp::BorderColor},
    {"motion", FocusRingProp::Motion},
}};

struct PropShorthandEntry {
    std::string_view alias;
    std::array<PropId, 2> targets;
};

constexpr std::array<PropShorthandEntry, 1> kPropShorthands = {{
    {"scale", {PropId::ScaleX, PropId::ScaleY}},
}};

constexpr std::array<std::string_view, 42> kBuiltinIcons = {{
    "document",
    "document_add",
    "folder",
    "save",
    "layers",
    "close",
    "check",
    "arrow_left",
    "arrow_right",
    "grid",
    "music",
    "settings",
    "play",
    "pause",
    "previous",
    "next",
    "repeat",
    "heart",
    "heart_outline",
    "volume",
    "volume_mute",
    "cpu",
    "memory",
    "monitor",
    "brush",
    "activity",
    "clock",
    "sun",
    "moon",
    "wifi",
    "wifi_off",
    "power",
    "battery",
    "search",
    "plus",
    "minus",
    "error",
    "refresh",
    "fullscreen",
    "restore",
    "split_horizontal",
    "split_vertical",
}};

constexpr std::array<std::pair<std::string_view, ValueType>, 7> kBuiltinTypes = {{
    {"string", ValueType::String},
    {"number", ValueType::Number},
    {"bool", ValueType::Bool},
    {"color", ValueType::Color},
    {"icon", ValueType::Icon},
    {"asset", ValueType::Asset},
    {"ActionRef", ValueType::ActionRef},
}};

static bool IconNameMatches(std::string_view builtin, std::string_view query) noexcept
{
    if (builtin.size() != query.size()) {
        return false;
    }

    for (std::size_t i = 0; i < builtin.size(); ++i) {
        const char a = builtin[i];
        const char b = query[i] == '-' ? '_' : query[i];
        if (a != b) {
            return false;
        }
    }
    return true;
}

} // namespace

const ControlDescriptor *FindControl(std::string_view name) noexcept
{
    for (const auto &entry : kControls) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

const ControlDescriptor *DescribeControl(ir::ControlKind kind) noexcept
{
    for (const auto &entry : kControls) {
        if (entry.kind == kind) {
            return &entry;
        }
    }
    return nullptr;
}

const PropDescriptor *FindProp(std::string_view name) noexcept
{
    for (const auto &entry : kProps) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

const PropDescriptor *DescribeProp(ir::PropId id) noexcept
{
    for (const auto &entry : kProps) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

std::optional<ir::StateTrigger> FindStateTrigger(std::string_view name) noexcept
{
    for (const auto &[label, trigger] : kStateTriggers) {
        if (label == name) {
            return trigger;
        }
    }
    return std::nullopt;
}

std::optional<ir::RegionPhase> FindRegionPhase(std::string_view name) noexcept
{
    for (const auto &[label, phase] : kRegionPhases) {
        if (label == name) {
            return phase;
        }
    }
    return std::nullopt;
}

std::optional<ViewportField> FindViewportField(std::string_view name) noexcept
{
    for (const auto &[label, field] : kViewportFields) {
        if (label == name) {
            return field;
        }
    }
    return std::nullopt;
}

std::optional<FocusRingProp> FindFocusRingProp(std::string_view name) noexcept
{
    for (const auto &[label, prop] : kFocusRingProps) {
        if (label == name) {
            return prop;
        }
    }
    return std::nullopt;
}

std::optional<std::uint32_t> ResolveEnumValue(EnumDomain domain, std::string_view name) noexcept
{
    if (domain == EnumDomain::Icon) {
        return FindBuiltinIcon(name);
    }

    for (const auto &entry : kEnumEntries) {
        if (entry.domain == domain && entry.name == name) {
            return entry.value;
        }
    }
    return std::nullopt;
}

std::optional<std::string_view> ResolveEnumName(EnumDomain domain, std::uint32_t value) noexcept
{
    if (domain == EnumDomain::Icon) {
        return ResolveBuiltinIconName(value);
    }

    for (const auto &entry : kEnumEntries) {
        if (entry.domain == domain && entry.value == value) {
            return entry.name;
        }
    }
    return std::nullopt;
}

std::optional<std::uint32_t> FindBuiltinIcon(std::string_view name) noexcept
{
    for (std::size_t i = 0; i < kBuiltinIcons.size(); ++i) {
        if (IconNameMatches(kBuiltinIcons[i], name)) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return std::nullopt;
}

std::optional<std::string_view> ResolveBuiltinIconName(std::uint32_t icon_id) noexcept
{
    if (icon_id >= kBuiltinIcons.size()) {
        return std::nullopt;
    }

    return kBuiltinIcons[icon_id];
}

std::optional<ir::ValueType> FindBuiltinType(std::string_view name) noexcept
{
    for (const auto &[label, type] : kBuiltinTypes) {
        if (label == name) {
            return type;
        }
    }
    return std::nullopt;
}

std::optional<ir::ValueType> InferThemeTokenType(std::string_view name) noexcept
{
    if (name.starts_with("font_") || name.starts_with("line_") || name.starts_with("space_") ||
        name.ends_with("_width") || name.ends_with("_height") || name.ends_with("_size") ||
        name.ends_with("_radius") || name.ends_with("_padding") || name.ends_with("_padding_x") ||
        name.ends_with("_padding_y") || name.ends_with("_inset") || name.ends_with("_gap") ||
        name.ends_with("_spacing") || name.ends_with("_blur") || name.ends_with("_y")) {
        return ValueType::Number;
    }

    return ValueType::Color;
}

void ExpandPropShorthand(std::string_view name, std::vector<ir::PropId> &out)
{
    for (const auto &entry : kPropShorthands) {
        if (entry.alias == name) {
            out.insert(out.end(), entry.targets.begin(), entry.targets.end());
            return;
        }
    }

    if (const auto *desc = FindProp(name)) {
        out.push_back(desc->id);
    }
}

} // namespace prism::lumen
