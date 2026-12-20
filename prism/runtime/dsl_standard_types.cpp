#include "dsl_native_geometry_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include <algorithm>
#include <array>
#include <iterator>
#include <set>
#include <utility>

namespace prism::runtime {
void RegisterStandardProperties(CatalogBuilder &);
void RegisterStandardValueTypes(CatalogBuilder &);
void RegisterStandardExtensions(CatalogBuilder &);
void RegisterStandardGeometry(CatalogBuilder &);
void RegisterStandardDomains(CatalogBuilder &);

namespace {
using PropertyGroup = std::set<DslProperty>;

PropertyGroup P(DslProperty property)
{
    return {property};
}

PropertyGroup operator|(const PropertyGroup &left, const PropertyGroup &right)
{
    PropertyGroup result = left;
    result.insert(right.begin(), right.end());
    return result;
}

PropertyGroup operator-(const PropertyGroup &left, const PropertyGroup &right)
{
    PropertyGroup result;
    std::set_difference(left.begin(), left.end(), right.begin(), right.end(),
                        std::inserter(result, result.end()));
    return result;
}

TypeDescriptor Type(std::uint64_t symbol, std::string name, Kind kind, DslProperty positional,
                    bool has_positional, bool children, bool label, const PropertyGroup &properties,
                    double spacing)
{
    TypeDescriptor type;
    type.key = {ModuleId{"Prism.Controls"}, StableSymbolId{symbol}};
    type.name = std::move(name);
    type.kind = kind;
    type.allows_children = children;
    if (label) {
        type.label_type = TypeKey{ModuleId{"Prism.Controls"}, StableSymbolId{113}};
    }
    type.default_spacing = spacing;
    if (kind == Kind::Image) {
        type.required_properties = {NativePropertyKey(DslProperty::Source)};
    }
    if (kind == Kind::Progress) {
        type.bounds = {{NativePropertyKey(DslProperty::Value), 0, 1}};
    }
    for (const auto property : properties) {
        type.properties.push_back(NativePropertyKey(property));
    }
    if (has_positional) {
        type.positional.push_back(NativePropertyKey(positional));
        if (label || kind == Kind::IconButton) {
            type.positional.push_back(NativePropertyKey(DslProperty::Action));
        }
    }
    return type;
}

void RegisterPrimitives(CatalogBuilder &builder)
{
    for (unsigned i = 0; i <= static_cast<unsigned>(Kind::Tooltip); ++i) {
        const auto kind = static_cast<Kind>(i);
        const bool contour = NativeContourKind(kind);
        builder.AddPrimitive({kind, contour});
    }
}
} // namespace

void RegisterStandardDsl(CatalogBuilder &builder)
{
    builder.AddModule({ModuleId{"Prism.Core"}, {}});
    builder.AddModule({ModuleId{"Prism.Controls"}, {ModuleId{"Prism.Core"}}});
    RegisterPrimitives(builder);
    RegisterStandardValueTypes(builder);
    TypeDescriptor content;
    content.key = {ModuleId{"Prism.Core"}, StableSymbolId{1}};
    content.name = "Content";
    content.lowering = TypeLowering::Content;
    content.content_type = ValueTypeKey{ModuleId{"Prism.Core"}, StableSymbolId{6}};
    builder.AddType(std::move(content));
    RegisterStandardProperties(builder);
    RegisterStandardExtensions(builder);
    RegisterStandardGeometry(builder);
    RegisterStandardDomains(builder);
    const auto size = P(DslProperty::Width) | P(DslProperty::Height) | P(DslProperty::X) |
                      P(DslProperty::Y) | P(DslProperty::Flex) | P(DslProperty::Inset) |
                      P(DslProperty::Anchor) | P(DslProperty::Visible) | P(DslProperty::Enabled) |
                      P(DslProperty::MinViewportWidth) | P(DslProperty::MaxViewportWidth) |
                      P(DslProperty::MinViewportHeight) | P(DslProperty::MaxViewportHeight);
    const auto effects = P(DslProperty::BorderWidth) | P(DslProperty::BorderColor) |
                         P(DslProperty::ShadowBlur) | P(DslProperty::ShadowX) |
                         P(DslProperty::ShadowY) | P(DslProperty::ShadowSpread) |
                         P(DslProperty::ShadowStyle) | P(DslProperty::ShadowColor) |
                         P(DslProperty::InnerShadowBlur) | P(DslProperty::InnerShadowColor) |
                         P(DslProperty::BackdropBlur) | P(DslProperty::Material) |
                         P(DslProperty::InputShape) | P(DslProperty::InnerShadowY);
    const auto container = size | P(DslProperty::Spacing) | P(DslProperty::Background) |
                           P(DslProperty::Padding) | P(DslProperty::Radius) | P(DslProperty::Clip) |
                           P(DslProperty::PaddingX) | P(DslProperty::PaddingY) |
                           P(DslProperty::Align) | P(DslProperty::Justify) |
                           P(DslProperty::Overflow) | effects;
    const auto visual =
        (container -
         (P(DslProperty::Material) | P(DslProperty::BackdropBlur) | P(DslProperty::InputShape))) |
        P(DslProperty::TranslateX) | P(DslProperty::TranslateY) | P(DslProperty::ScaleX) |
        P(DslProperty::ScaleY) | P(DslProperty::OriginX) | P(DslProperty::OriginY) |
        P(DslProperty::Opacity) | P(DslProperty::SliderPart) | P(DslProperty::ScrollPart);
    const std::array components{
        Type(101, "Tooltip", Kind::Tooltip, DslProperty::TooltipFor, true, true, false,
             container | P(DslProperty::TooltipFor) | P(DslProperty::TooltipDelayMs), 0),
        Type(102, "Menu", Kind::Menu, DslProperty::PopupFor, true, true, false,
             container | P(DslProperty::PopupFor), 0),
        Type(103, "MenuItem", Kind::MenuItem, DslProperty::Action, false, true, false,
             container | P(DslProperty::Action), 0),
        Type(104, "MenuBack", Kind::MenuBack, DslProperty::Text, false, true, false, container, 0),
        Type(105, "Popup", Kind::Popup, DslProperty::PopupFor, true, true, false,
             container | P(DslProperty::PopupFor), 0),
        Type(106, "ScrollView", Kind::ScrollView, DslProperty::Text, false, true, false,
             (container - (P(DslProperty::Padding) | P(DslProperty::PaddingX) |
                           P(DslProperty::PaddingY) | P(DslProperty::Spacing) |
                           P(DslProperty::Align) | P(DslProperty::Justify) | P(DslProperty::Clip) |
                           P(DslProperty::Overflow))) |
                 P(DslProperty::ScrollSpeed),
             0),
        Type(107, "Slider", Kind::Slider, DslProperty::Value, false, true, false,
             container | P(DslProperty::Value) | P(DslProperty::Minimum) | P(DslProperty::Maximum) |
                 P(DslProperty::Step) | P(DslProperty::Action),
             0),
        Type(108, "HStack", Kind::Row, DslProperty::Text, false, true, false, container, 8),
        Type(109, "VStack", Kind::Column, DslProperty::Text, false, true, false, container, 8),
        Type(110, "Card", Kind::Box, DslProperty::Text, false, true, false, container, 8),
        Type(111, "TextField", Kind::TextField, DslProperty::Text, true, false, false,
             container | P(DslProperty::Text) | P(DslProperty::Placeholder) |
                 P(DslProperty::PlaceholderColor) | P(DslProperty::Action) | P(DslProperty::Font) |
                 P(DslProperty::LineHeight) | P(DslProperty::Foreground),
             0),
        Type(112, "TextArea", Kind::TextArea, DslProperty::Text, true, false, false,
             container | P(DslProperty::Text) | P(DslProperty::Placeholder) |
                 P(DslProperty::PlaceholderColor) | P(DslProperty::Action) | P(DslProperty::Font) |
                 P(DslProperty::LineHeight) | P(DslProperty::Foreground),
             0),
        Type(113, "Text", Kind::Text, DslProperty::Text, true, false, false,
             size | P(DslProperty::Text) | P(DslProperty::Font) | P(DslProperty::LineHeight) |
                 P(DslProperty::Foreground) | P(DslProperty::Background) | P(DslProperty::Clip) |
                 P(DslProperty::Overflow),
             0),
        Type(114, "Button", Kind::Box, DslProperty::Text, true, false, true,
             container | P(DslProperty::Text) | P(DslProperty::Action) |
                 P(DslProperty::Foreground) | P(DslProperty::Font) | P(DslProperty::LineHeight),
             0),
        Type(115, "Image", Kind::Image, DslProperty::Source, true, false, false,
             size | P(DslProperty::Source) | P(DslProperty::Clip) | P(DslProperty::Radius) |
                 P(DslProperty::ImageFit),
             0),
        Type(116, "Icon", Kind::Icon, DslProperty::Icon, true, false, false,
             size | P(DslProperty::Icon) | P(DslProperty::Foreground), 0),
        Type(117, "IconButton", Kind::IconButton, DslProperty::Icon, true, false, false,
             container | P(DslProperty::Icon) | P(DslProperty::Foreground) | P(DslProperty::Action),
             0),
        Type(118, "Separator", Kind::Separator, DslProperty::Text, false, false, false,
             size | P(DslProperty::Background), 0),
        Type(119, "Progress", Kind::Progress, DslProperty::Value, false, false, false,
             container | P(DslProperty::Value) | P(DslProperty::Foreground), 0),
        Type(120, "Toggle", Kind::Toggle, DslProperty::Checked, false, false, false,
             container | P(DslProperty::Checked) | P(DslProperty::Foreground) |
                 P(DslProperty::Action),
             0),
        Type(121, "RadioGroup", Kind::RadioGroup, DslProperty::Text, false, true, false,
             container | P(DslProperty::SelectedKey) | P(DslProperty::Action), 8),
        Type(122, "SegmentGroup", Kind::SegmentGroup, DslProperty::Text, false, true, false,
             container | P(DslProperty::SelectedKey) | P(DslProperty::Action), 0),
        Type(123, "Radio", Kind::Radio, DslProperty::OptionKey, true, true, false,
             container | P(DslProperty::OptionKey), 0),
        Type(124, "Segment", Kind::Segment, DslProperty::OptionKey, true, true, false,
             container | P(DslProperty::OptionKey), 0),
        Type(125, "Checkbox", Kind::Checkbox, DslProperty::Checked, false, true, false,
             container | P(DslProperty::Checked) | P(DslProperty::Action), 0),
        Type(126, "InteractionTarget", Kind::InteractionTarget, DslProperty::Text, false, true,
             false, container | P(DslProperty::Action), 0),
        Type(127, "Visual", Kind::Visual, DslProperty::Text, false, true, false, visual, 0),
    };
    for (const auto &type : components) {
        builder.AddType(type);
    }
    PropertyDescriptor mount;
    mount.key = {ModuleId{"Prism.Controls"}, StableSymbolId{1001}};
    mount.name = "component";
    mount.type = DslValueType::String;
    mount.stored_type = StoredValueType::String;
    mount.sources = SourceBit(ValueSource::Literal);
    mount.string_limit = 128;
    mount.allow_empty = false;
    builder.AddProperty(mount);
    auto slot = Type(128, "Slot", Kind::Box, DslProperty::Text, false, true, false, container, 8);
    slot.lowering = TypeLowering::Slot;
    slot.slot_component = mount.key;
    slot.properties.push_back(mount.key);
    slot.required_properties.push_back(mount.key);
    builder.AddType(std::move(slot));
}
} // namespace prism::runtime
