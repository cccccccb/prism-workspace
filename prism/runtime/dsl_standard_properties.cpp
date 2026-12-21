#include "dsl_native_properties_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/runtime/dsl_schema.hpp"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace prism::runtime {
namespace {

DslValueType ToDslValueType(const ui::PropMeta &meta) noexcept
{
    if (meta.Has(ui::PropFlags::LegacyTextType)) {
        return DslValueType::Text;
    }
    switch (meta.value_type) {
    case ui::ValueType::Number:
        return DslValueType::Number;
    case ui::ValueType::Bool:
        return DslValueType::Boolean;
    case ui::ValueType::Color:
        return DslValueType::Color;
    default:
        return DslValueType::String;
    }
}

StoredValueType ToStoredValueType(const ui::PropMeta &meta) noexcept
{
    if (meta.Has(ui::PropFlags::ResourceStored)) {
        return StoredValueType::Resource;
    }
    switch (meta.value_type) {
    case ui::ValueType::Number:
        return StoredValueType::Number;
    case ui::ValueType::Bool:
        return StoredValueType::Boolean;
    case ui::ValueType::Color:
        return StoredValueType::Color;
    default:
        return StoredValueType::String;
    }
}

std::uint64_t LegacyTransitionKindBits(DslProperty id) noexcept
{
    switch (id) {
    case DslProperty::Background:
    case DslProperty::TranslateX:
    case DslProperty::TranslateY:
    case DslProperty::ScaleX:
    case DslProperty::ScaleY:
    case DslProperty::Opacity:
        return KindBit(Kind::Visual);
    case DslProperty::Foreground:
        return KindBit(Kind::Text) | KindBit(Kind::Icon) | KindBit(Kind::IconButton) |
               KindBit(Kind::Progress) | KindBit(Kind::Toggle);
    case DslProperty::Value:
        return KindBit(Kind::Progress);
    default:
        return 0ULL;
    }
}

PropertyDescriptor BuildDescriptorFromMeta(const ui::PropMeta &meta)
{
    PropertyDescriptor property;
    property.key = NativePropertyKey(meta.id);
    property.name = std::string(meta.RuntimeName());
    property.target = meta.id;
    property.type = ToDslValueType(meta);
    property.affects = meta.dirty;
    property.stored_type = ToStoredValueType(meta);

    if (meta.Has(ui::PropFlags::Themeable)) {
        property.sources |= SourceBit(ValueSource::Theme);
    }
    if (meta.Has(ui::PropFlags::LiteralOnly)) {
        property.sources = SourceBit(ValueSource::Literal);
    }
    if (meta.Has(ui::PropFlags::ModifierDefault)) {
        property.modifier_default = true;
    }

    property.min_value = meta.min_value;
    property.max_value = meta.max_value;
    property.allow_zero = meta.allow_zero;
    property.allow_empty = meta.allow_empty;
    if (meta.string_limit > 0) {
        property.string_limit = meta.string_limit;
    }

    const std::uint64_t transitions = LegacyTransitionKindBits(meta.id);
    for (std::size_t i = 0; i < ui::kControlCount; ++i) {
        const auto kind = static_cast<Kind>(i);
        if (!ui::IsScenePrimitive(kind)) {
            continue;
        }
        if ((transitions & KindBit(kind)) != 0ULL) {
            property.transition_kinds.push_back(kind);
            if (meta.id != DslProperty::Value) {
                property.state_kinds.push_back(kind);
            }
        }
    }
    if (meta.id == DslProperty::OriginX || meta.id == DslProperty::OriginY) {
        property.state_kinds = {Kind::Visual};
    }

    if (meta.value_type == ui::ValueType::Enum && meta.enum_domain != ui::EnumDomain::None) {
        const bool omit_zero = meta.Has(ui::PropFlags::OmitNoneEnumInCatalog);
        for (const auto &entry : ui::kEnumEntries) {
            if (entry.domain != meta.enum_domain) {
                continue;
            }
            if (omit_zero && entry.value == 0U) {
                continue;
            }
            property.accepted_strings.emplace_back(entry.name);
        }
    }

    if (!property.accepted_strings.empty()) {
        property.value_type = ValueTypeKey{{"Prism.Core"}, {100U + static_cast<unsigned>(meta.id)}};
    } else {
        switch (property.type) {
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
            if (property.stored_type != StoredValueType::Resource) {
                property.value_type = ValueTypeKey{{"Prism.Core"}, {3}};
            } else {
                property.value_type = ValueTypeKey{{"Prism.Core"}, {8}};
                property.resource =
                    ResourceContract{ResourceKind::Image, {"image/png"}, 16 * 1024 * 1024};
            }
            break;
        }
    }

    return property;
}

std::vector<PropertyDescriptor> BuildNativeProperties()
{
    std::vector<PropertyDescriptor> result;
    result.reserve(ui::kPropCount);
    for (const auto &meta : ui::kPropMetas) {
        if (!meta.Has(ui::PropFlags::SceneBound)) {
            continue;
        }
        result.push_back(BuildDescriptorFromMeta(meta));
    }
    return result;
}

const std::vector<PropertyDescriptor> &NativeProperties()
{
    static const auto properties = BuildNativeProperties();
    return properties;
}

} // namespace

PropertyKey NativePropertyKey(DslProperty property)
{
    // Native slots have fixed semantic identities independent of registration order.
    return {ModuleId{"Prism.Core"}, StableSymbolId{static_cast<unsigned>(property) + 1U}};
}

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
