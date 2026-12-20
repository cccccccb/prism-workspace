#include "dsl_native_domains_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include <array>
#include <utility>

namespace prism::runtime {
namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;
const ModuleId module{"Prism.Theme"};

DomainFieldDescriptor Scalar(std::string name, Role role, StoredValueType storage,
                             double minimum = 0, double maximum = 16384)
{
    DomainFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = true;
    field.contract.sources = SourceBit(ValueSource::Literal);
    field.contract.stored_type = storage;
    field.contract.min_value = minimum;
    field.contract.max_value = maximum;
    switch (storage) {
    case StoredValueType::Number:
        field.contract.type = DslValueType::Number;
        field.contract.sources |= SourceBit(ValueSource::Theme);
        break;
    case StoredValueType::Color:
        field.contract.type = DslValueType::Color;
        field.contract.sources |= SourceBit(ValueSource::Theme);
        break;
    case StoredValueType::Boolean:
        field.contract.type = DslValueType::Boolean;
        break;
    case StoredValueType::Resource:
        throw CatalogError(CatalogErrorCode::InvalidDescriptor,
                           "Theme fields cannot store resource handles");
    case StoredValueType::String:
        field.contract.type = DslValueType::String;
        field.contract.string_limit = 64;
        field.contract.allow_empty = false;
        break;
    }
    return field;
}

DomainFieldDescriptor Text(std::string name, Role role, std::size_t limit = 64)
{
    auto field = Scalar(std::move(name), role, StoredValueType::String);
    field.contract.string_limit = limit;
    return field;
}

DomainFieldDescriptor Number(std::string name, Role role, double minimum, double maximum)
{
    return Scalar(std::move(name), role, StoredValueType::Number, minimum, maximum);
}

DomainFieldDescriptor Color(std::string name, Role role)
{
    return Scalar(std::move(name), role, StoredValueType::Color);
}

DomainFieldDescriptor Enum(std::string name, Role role, unsigned symbol)
{
    auto field = Text(std::move(name), role);
    field.value_type = ValueTypeKey{module, {symbol}};
    return field;
}

DomainFieldDescriptor Optional(DomainFieldDescriptor field)
{
    field.required = false;
    return field;
}

std::array<DomainDescriptor, 9> Descriptors()
{
    return {
        {{{module, {1}},
          "Theme",
          Strategy::Theme,
          true,
          {Text("id", Role::Id), Text("name", Role::Name, 256), Text("motion", Role::Motion),
           Optional(Text("iconTheme", Role::IconTheme, 64))},
          {Strategy::ThemeNumber, Strategy::ThemeColor, Strategy::ThemeGradient,
           Strategy::ThemePalette, Strategy::ThemeMaterial, Strategy::ThemeLayout,
           Strategy::ThemeControls, Strategy::ThemeDecoration},
          768,
          {Role::Id}},
         {{module, {2}},
          "Number",
          Strategy::ThemeNumber,
          false,
          {Text("name", Role::Name), Number("value", Role::Value, -16384, 16384)},
          {},
          0,
          {Role::Name}},
         {{module, {3}},
          "Color",
          Strategy::ThemeColor,
          false,
          {Text("name", Role::Name), Color("value", Role::Value)},
          {},
          0,
          {Role::Name}},
         {{module, {4}},
          "Palette",
          Strategy::ThemePalette,
          false,
          {Enum("scheme", Role::Scheme, 9)},
          {Strategy::ThemeNumber, Strategy::ThemeColor, Strategy::ThemeGradient},
          256,
          {Role::Scheme}},
         {{module, {5}},
          "Material",
          Strategy::ThemeMaterial,
          false,
          {Text("name", Role::Name), Color("tint", Role::Tint),
           Number("radius", Role::Radius, 0, 256), Number("blur", Role::Blur, 0, 48),
           Number("borderWidth", Role::BorderWidth, 0, 32), Color("border", Role::Border),
           Number("shadowBlur", Role::ShadowBlur, 0, 128),
           Number("shadowY", Role::ShadowY, -128, 128), Color("shadow", Role::Shadow),
           Optional(Number("shadowSpread", Role::ShadowSpread, -64, 64)),
           Optional(Enum("shadowStyle", Role::ShadowStyle, 13)),
           Optional(Number("ambientShadowBlur", Role::AmbientShadowBlur, 0, 128)),
           Optional(Number("ambientShadowY", Role::AmbientShadowY, -128, 128)),
           Optional(Number("ambientShadowSpread", Role::AmbientShadowSpread, -64, 64)),
           Optional(Color("ambientShadow", Role::AmbientShadow)),
           Number("innerShadowBlur", Role::InnerShadowBlur, 0, 128),
           Number("innerShadowY", Role::InnerShadowY, -128, 128),
           Color("innerShadow", Role::InnerShadow), Enum("inputShape", Role::InputShape, 10)},
          {},
          0,
          {Role::Name}},
         {{module, {6}},
          "Layout",
          Strategy::ThemeLayout,
          false,
          {Number("topbarSurfaceHeight", Role::TopbarSurfaceHeight, 0, 4096),
           Number("dockSurfaceHeight", Role::DockSurfaceHeight, 0, 4096),
           Number("dockMaxWidth", Role::DockMaxWidth, 1, 8192),
           Number("outerGap", Role::OuterGap, 0, 256), Number("innerGap", Role::InnerGap, 0, 256)},
          {},
          0,
          {}},
         {{module, {7}},
          "Controls",
          Strategy::ThemeControls,
          false,
          {Color("hover", Role::Hover), Color("focus", Role::Focus),
           Color("toggleKnob", Role::ToggleKnob), Number("focusWidth", Role::FocusWidth, 0, 32),
           Number("toggleInset", Role::ToggleInset, 0, 64),
           Number("toggleKnobRadius", Role::ToggleKnobRadius, 0, 256),
           Number("toggleTrackRadius", Role::ToggleTrackRadius, 0, 256),
           Number("innerShadowY", Role::InnerShadowY, -128, 128)},
          {},
          0,
          {}},
         {{module, {8}},
          "Decoration",
          Strategy::ThemeDecoration,
          false,
          {Enum("state", Role::State, 11), Enum("shape", Role::Shape, 12),
           Scalar("enabled", Role::Enabled, StoredValueType::Boolean),
           Number("borderWidth", Role::BorderWidth, 0, 32), Color("border", Role::Border),
           Number("shadowBlur", Role::ShadowBlur, 0, 128),
           Number("shadowY", Role::ShadowY, -128, 128), Color("shadow", Role::Shadow)},
          {},
          0,
          {Role::State}},
         {{module, {14}},
          "Gradient",
          Strategy::ThemeGradient,
          false,
          {Text("name", Role::Name), Text("value", Role::Value, 512)},
          {},
          0,
          {Role::Name}}}};
}

ValueTypeDescriptor Enumeration(unsigned symbol, std::string name,
                                std::vector<EnumMemberDescriptor> members)
{
    ValueTypeDescriptor type;
    type.key = {module, {symbol}};
    type.name = std::move(name);
    type.contract = Text("", Role::Name).contract;
    type.members = std::move(members);
    return type;
}
} // namespace

const DomainDescriptor &NativeThemeDomainDescriptor(DomainStrategy strategy)
{
    static const auto descriptors = Descriptors();
    const auto index = static_cast<unsigned>(strategy) - static_cast<unsigned>(Strategy::Theme);
    if (index >= descriptors.size()) {
        throw CatalogError(CatalogErrorCode::InvalidDescriptor, "Unknown domain strategy");
    }
    return descriptors[index];
}

void RegisterStandardThemeDomains(CatalogBuilder &builder)
{
    builder.AddModule({module, {{"Prism.Core"}}});
    builder.AddValueType(Enumeration(
        9, "Scheme", {{"Dark", std::string("dark"), 0}, {"Light", std::string("light"), 1}}));
    builder.AddValueType(Enumeration(
        10, "InputShape",
        {{"Visible", std::string("visible"), 0}, {"Bounds", std::string("bounds"), 1}}));
    builder.AddValueType(Enumeration(11, "DecorationState",
                                     {{"Normal", std::string("normal"), 0},
                                      {"Focused", std::string("focused"), 1},
                                      {"Fullscreen", std::string("fullscreen"), 2}}));
    builder.AddValueType(
        Enumeration(12, "DecorationShape", {{"Window", std::string("window"), 0}}));
    builder.AddValueType(
        Enumeration(13, "ShadowStyle",
                    {{"Normal", std::string("normal"), 0}, {"Outer", std::string("outer"), 1}}));
    for (const auto &descriptor : Descriptors()) {
        builder.AddDomain(descriptor);
    }
}
} // namespace prism::runtime
