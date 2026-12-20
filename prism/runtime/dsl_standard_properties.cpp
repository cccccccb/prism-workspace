#include "dsl_native_properties_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include <array>
#include <utility>

namespace prism::runtime {
namespace {
PropertyDescriptor Property(std::string name, DslProperty target, DslValueType type, Dirty affects,
                            StoredValueType stored, double minimum = 0, double maximum = 16384,
                            bool allow_zero = true, std::uint64_t transitions = 0)
{
    PropertyDescriptor property;
    property.key = NativePropertyKey(target);
    property.name = std::move(name);
    property.target = target;
    property.type = type;
    property.affects = affects;
    property.stored_type = stored;
    if (type == DslValueType::Number || type == DslValueType::Color) {
        property.sources |= SourceBit(ValueSource::Theme);
    }
    property.min_value = minimum;
    property.max_value = maximum;
    property.allow_zero = allow_zero;
    for (unsigned i = 0; i <= static_cast<unsigned>(Kind::Tooltip); ++i) {
        const auto kind = static_cast<Kind>(i);
        if (transitions & KindBit(kind)) {
            property.transition_kinds.push_back(kind);
            if (target != DslProperty::Value) {
                property.state_kinds.push_back(kind);
            }
        }
    }
    switch (type) {
    case DslValueType::Number:
        property.value_type = ValueTypeKey{{"Prism.Core"}, {1}};
        break;
    case DslValueType::Boolean:
        property.value_type = ValueTypeKey{{"Prism.Core"}, {2}};
        break;
    case DslValueType::Color:
        property.value_type = ValueTypeKey{{"Prism.Core"}, {4}};
        break;
    case DslValueType::String:
    case DslValueType::Text:
        if (stored != StoredValueType::Resource) {
            property.value_type = ValueTypeKey{{"Prism.Core"}, {3}};
        } else {
            property.value_type = ValueTypeKey{{"Prism.Core"}, {8}};
            property.resource =
                ResourceContract{ResourceKind::Image, {"image/png"}, 16 * 1024 * 1024};
        }
        break;
    }
    return property;
}

void SetStringRules(PropertyDescriptor &property)
{
    switch (*property.target) {
    case DslProperty::OptionKey:
    case DslProperty::PopupFor:
    case DslProperty::TooltipFor:
        property.allow_empty = false;
        [[fallthrough]];
    case DslProperty::SelectedKey:
        property.string_limit = 128;
        break;
    case DslProperty::ScrollPart:
        property.accepted_strings = {"track", "thumb"};
        break;
    case DslProperty::SliderPart:
        property.accepted_strings = {"track", "fill", "thumb"};
        break;
    case DslProperty::Align:
        property.accepted_strings = {"start", "center", "end", "stretch"};
        break;
    case DslProperty::Justify:
        property.accepted_strings = {"start", "center", "end", "spaceBetween"};
        break;
    case DslProperty::Anchor:
        property.accepted_strings = {"fill", "left", "center", "right"};
        break;
    case DslProperty::Overflow:
        property.accepted_strings = {"visible", "clip"};
        break;
    case DslProperty::InputShape:
        property.accepted_strings = {"visible", "bounds"};
        break;
    case DslProperty::ImageFit:
        property.accepted_strings = {"fill", "contain", "cover"};
        break;
    case DslProperty::ShadowStyle:
        property.accepted_strings = {"normal", "outer"};
        break;
    case DslProperty::Icon:
        property.string_limit = 256;
        break;
    default:
        break;
    }
}
} // namespace

PropertyKey NativePropertyKey(DslProperty property)
{
    // Native slots have fixed semantic identities independent of registration order.
    return {ModuleId{"Prism.Core"}, StableSymbolId{static_cast<unsigned>(property) + 1U}};
}

namespace {
std::vector<PropertyDescriptor> BuildNativeProperties()
{
    const std::array properties{
        Property("tooltipFor", DslProperty::TooltipFor, DslValueType::String, Dirty::None,
                 StoredValueType::String),
        Property("tooltipDelayMs", DslProperty::TooltipDelayMs, DslValueType::Number, Dirty::None,
                 StoredValueType::Number, 0, 10000),
        Property("hoverAction", DslProperty::HoverAction, DslValueType::String, Dirty::None,
                 StoredValueType::String),
        Property("popupFor", DslProperty::PopupFor, DslValueType::String, Dirty::None,
                 StoredValueType::String),
        Property("scrollSpeed", DslProperty::ScrollSpeed, DslValueType::Number, Dirty::None,
                 StoredValueType::Number, 0.1, 32),
        Property("scrollPart", DslProperty::ScrollPart, DslValueType::String, Dirty::None,
                 StoredValueType::String),
        Property("minimum", DslProperty::Minimum, DslValueType::Number, Dirty::None,
                 StoredValueType::Number, -1e12, 1e12),
        Property("maximum", DslProperty::Maximum, DslValueType::Number, Dirty::None,
                 StoredValueType::Number, -1e12, 1e12),
        Property("step", DslProperty::Step, DslValueType::Number, Dirty::None,
                 StoredValueType::Number, 0, 2e12),
        Property("sliderPart", DslProperty::SliderPart, DslValueType::String, Dirty::None,
                 StoredValueType::String),
        Property("selectedKey", DslProperty::SelectedKey, DslValueType::String, Dirty::Paint,
                 StoredValueType::String),
        Property("key", DslProperty::OptionKey, DslValueType::String, Dirty::None,
                 StoredValueType::String),
        Property("lineHeight", DslProperty::LineHeight, DslValueType::Number,
                 Dirty::Layout | Dirty::Paint, StoredValueType::Number, 0, 512),
        Property("enabled", DslProperty::Enabled, DslValueType::Boolean, Dirty::Paint,
                 StoredValueType::Boolean),
        Property("minViewportWidth", DslProperty::MinViewportWidth, DslValueType::Number,
                 Dirty::Layout | Dirty::Paint | Dirty::Composite, StoredValueType::Number),
        Property("maxViewportWidth", DslProperty::MaxViewportWidth, DslValueType::Number,
                 Dirty::Layout | Dirty::Paint | Dirty::Composite, StoredValueType::Number),
        Property("minViewportHeight", DslProperty::MinViewportHeight, DslValueType::Number,
                 Dirty::Layout | Dirty::Paint | Dirty::Composite, StoredValueType::Number),
        Property("maxViewportHeight", DslProperty::MaxViewportHeight, DslValueType::Number,
                 Dirty::Layout | Dirty::Paint | Dirty::Composite, StoredValueType::Number),
        Property("width", DslProperty::Width, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("height", DslProperty::Height, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("x", DslProperty::X, DslValueType::Number, Dirty::Layout, StoredValueType::Number,
                 -16384, 16384),
        Property("y", DslProperty::Y, DslValueType::Number, Dirty::Layout, StoredValueType::Number,
                 -16384, 16384),
        Property("font", DslProperty::Font, DslValueType::Number, Dirty::Layout | Dirty::Paint,
                 StoredValueType::Number, 0, 16384, false),
        Property("spacing", DslProperty::Spacing, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("background", DslProperty::Background, DslValueType::Color, Dirty::Paint,
                 StoredValueType::Color, 0, 16384, true, KindBit(Kind::Visual)),
        Property("foreground", DslProperty::Foreground, DslValueType::Color, Dirty::Paint,
                 StoredValueType::Color, 0, 16384, true,
                 KindBit(Kind::Text) | KindBit(Kind::Icon) | KindBit(Kind::IconButton) |
                     KindBit(Kind::Progress) | KindBit(Kind::Toggle)),
        Property("padding", DslProperty::Padding, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("cornerRadius", DslProperty::Radius, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, 0, 256),
        Property("clip", DslProperty::Clip, DslValueType::Boolean, Dirty::Paint,
                 StoredValueType::Boolean),
        Property("action", DslProperty::Action, DslValueType::String, Dirty::None,
                 StoredValueType::String),
        Property("text", DslProperty::Text, DslValueType::Text, Dirty::Layout | Dirty::Paint,
                 StoredValueType::String),
        Property("placeholder", DslProperty::Placeholder, DslValueType::Text, Dirty::Paint,
                 StoredValueType::String),
        Property("placeholderColor", DslProperty::PlaceholderColor, DslValueType::Color,
                 Dirty::Paint, StoredValueType::Color),
        Property("source", DslProperty::Source, DslValueType::String, Dirty::Layout | Dirty::Paint,
                 StoredValueType::Resource),
        Property("align", DslProperty::Align, DslValueType::String, Dirty::Layout,
                 StoredValueType::String),
        Property("justify", DslProperty::Justify, DslValueType::String, Dirty::Layout,
                 StoredValueType::String),
        Property("anchor", DslProperty::Anchor, DslValueType::String, Dirty::Layout,
                 StoredValueType::String),
        Property("overflow", DslProperty::Overflow, DslValueType::String, Dirty::Paint,
                 StoredValueType::String),
        Property("flex", DslProperty::Flex, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("inset", DslProperty::Inset, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("paddingX", DslProperty::PaddingX, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("paddingY", DslProperty::PaddingY, DslValueType::Number, Dirty::Layout,
                 StoredValueType::Number),
        Property("borderWidth", DslProperty::BorderWidth, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number),
        Property("borderColor", DslProperty::BorderColor, DslValueType::Color, Dirty::Paint,
                 StoredValueType::Color),
        Property("shadowBlur", DslProperty::ShadowBlur, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number),
        Property("shadowX", DslProperty::ShadowX, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, -16384),
        Property("shadowY", DslProperty::ShadowY, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, -16384),
        Property("shadowSpread", DslProperty::ShadowSpread, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, -64, 64),
        Property("shadowStyle", DslProperty::ShadowStyle, DslValueType::String, Dirty::Paint,
                 StoredValueType::String),
        Property("shadowColor", DslProperty::ShadowColor, DslValueType::Color, Dirty::Paint,
                 StoredValueType::Color),
        Property("innerShadowBlur", DslProperty::InnerShadowBlur, DslValueType::Number,
                 Dirty::Paint, StoredValueType::Number),
        Property("innerShadowColor", DslProperty::InnerShadowColor, DslValueType::Color,
                 Dirty::Paint, StoredValueType::Color),
        Property("icon", DslProperty::Icon, DslValueType::String, Dirty::Paint,
                 StoredValueType::String),
        Property("value", DslProperty::Value, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, -1e12, 1e12, true, KindBit(Kind::Progress)),
        Property("checked", DslProperty::Checked, DslValueType::Boolean, Dirty::Paint,
                 StoredValueType::Boolean),
        Property("fit", DslProperty::ImageFit, DslValueType::String, Dirty::Paint,
                 StoredValueType::String),
        Property("backdropBlur", DslProperty::BackdropBlur, DslValueType::Number, Dirty::Composite,
                 StoredValueType::Number, 0, 48),
        Property("material", DslProperty::Material, DslValueType::String,
                 Dirty::Paint | Dirty::Composite, StoredValueType::String),
        Property("inputShape", DslProperty::InputShape, DslValueType::String, Dirty::Composite,
                 StoredValueType::String),
        Property("innerShadowY", DslProperty::InnerShadowY, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, -16384),
        Property("visible", DslProperty::Visible, DslValueType::Boolean,
                 Dirty::Layout | Dirty::Paint | Dirty::Composite, StoredValueType::Boolean),
        Property("translateX", DslProperty::TranslateX, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, -8192, 8192, true, KindBit(Kind::Visual)),
        Property("translateY", DslProperty::TranslateY, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, -8192, 8192, true, KindBit(Kind::Visual)),
        Property("scaleX", DslProperty::ScaleX, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, .01, 8, false, KindBit(Kind::Visual)),
        Property("scaleY", DslProperty::ScaleY, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, .01, 8, false, KindBit(Kind::Visual)),
        Property("originX", DslProperty::OriginX, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, 0, 1),
        Property("originY", DslProperty::OriginY, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, 0, 1),
        Property("opacity", DslProperty::Opacity, DslValueType::Number, Dirty::Paint,
                 StoredValueType::Number, 0, 1, true, KindBit(Kind::Visual)),
    };

    std::vector<PropertyDescriptor> result;
    for (auto property : properties) {
        SetStringRules(property);
        if (!property.accepted_strings.empty()) {
            property.value_type =
                ValueTypeKey{{"Prism.Core"}, {100 + static_cast<unsigned>(*property.target)}};
        }
        if (property.target == DslProperty::OriginX || property.target == DslProperty::OriginY) {
            property.state_kinds = {Kind::Visual};
        }
        switch (*property.target) {
        case DslProperty::Minimum:
        case DslProperty::Maximum:
        case DslProperty::Step:
        case DslProperty::SliderPart:
        case DslProperty::ScrollPart:
        case DslProperty::PopupFor:
        case DslProperty::TooltipFor:
        case DslProperty::OptionKey:
        case DslProperty::Material:
            property.sources = SourceBit(ValueSource::Literal);
            break;
        case DslProperty::Clip:
            property.modifier_default = true;
            break;
        default:
            break;
        }
        result.push_back(std::move(property));
    }
    return result;
}

const std::vector<PropertyDescriptor> &NativeProperties()
{
    static const auto properties = BuildNativeProperties();
    return properties;
}
} // namespace

const PropertyDescriptor *NativePropertyDescriptor(DslProperty slot)
{
    for (const auto &property : NativeProperties()) {
        if (property.target == slot) {
            return &property;
        }
    }
    return nullptr;
}

void RegisterStandardEnumTypes(CatalogBuilder &builder)
{
    for (const auto &property : NativeProperties()) {
        if (property.accepted_strings.empty()) {
            continue;
        }
        ValueTypeDescriptor type;
        type.key = *property.value_type;
        type.name = property.name;
        type.name.front() = static_cast<char>(type.name.front() - 'a' + 'A');
        type.contract = static_cast<const ValueContract &>(property);
        type.contract.sources = SourceBit(ValueSource::Literal) | SourceBit(ValueSource::Model);
        for (const auto &name : property.accepted_strings) {
            // Member spelling is authored and registered; never inferred by the binder.
            std::string member;
            bool upper = false;
            for (const char c : name) {
                if (c == '-') {
                    upper = true;
                    continue;
                }
                member += upper && c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
                upper = false;
            }
            type.members.push_back({std::move(member), name});
        }
        builder.AddValueType(std::move(type));
    }
}

void RegisterStandardProperties(CatalogBuilder &builder)
{
    for (const auto &property : NativeProperties()) {
        builder.AddProperty(property);
    }
}
} // namespace prism::runtime
