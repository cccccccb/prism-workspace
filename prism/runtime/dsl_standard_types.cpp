#include "dsl_native_geometry_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/ui/ui_schema.hpp"

#include <cstddef>
#include <string>
#include <utility>

namespace prism::runtime {
void RegisterStandardProperties(CatalogBuilder &);
void RegisterStandardValueTypes(CatalogBuilder &);
void RegisterStandardExtensions(CatalogBuilder &);
void RegisterStandardGeometry(CatalogBuilder &);
void RegisterStandardDomains(CatalogBuilder &);

namespace {

void AppendMaskProperties(TypeDescriptor &type, const PropertyMask &mask)
{
    for (std::size_t i = 0; i < ui::kPropCount; ++i) {
        const auto prop = static_cast<DslProperty>(i);
        if (mask.Test(prop) && ui::MetaOf(prop).Has(ui::PropFlags::SceneBound)) {
            type.properties.push_back(NativePropertyKey(prop));
        }
    }
}

std::optional<DslProperty> CatalogPositionalProp(const ui::ControlMeta &meta) noexcept
{
    switch (meta.kind) {
    case Kind::Tooltip:
        return DslProperty::TooltipFor;
    case Kind::Menu:
    case Kind::Popup:
        return DslProperty::PopupFor;
    case Kind::TextField:
    case Kind::TextArea:
    case Kind::Text:
        return DslProperty::Text;
    case Kind::Image:
        return DslProperty::Source;
    case Kind::Icon:
    case Kind::IconButton:
        return DslProperty::Icon;
    case Kind::Radio:
    case Kind::Segment:
        return DslProperty::OptionKey;
    default:
        return std::nullopt;
    }
}

TypeDescriptor BuildTypeFromMeta(const ui::ControlMeta &meta)
{
    TypeDescriptor type;
    type.key = {ModuleId{"Prism.Controls"}, StableSymbolId{meta.catalog_symbol_id}};
    type.name = std::string(meta.dsl_name);
    type.kind = meta.kind;
    type.allows_children = meta.Has(ui::ControlFlags::AllowsChildren);
    type.default_spacing = meta.default_spacing;

    if (meta.kind == Kind::Image) {
        type.required_properties = {NativePropertyKey(DslProperty::Source)};
    }
    if (meta.kind == Kind::Progress) {
        type.bounds = {{NativePropertyKey(DslProperty::Value), 0, 1}};
    }

    AppendMaskProperties(type, meta.allowed_properties);

    if (const auto positional = CatalogPositionalProp(meta)) {
        type.positional.push_back(NativePropertyKey(*positional));
        if (meta.kind == Kind::IconButton) {
            type.positional.push_back(NativePropertyKey(DslProperty::Action));
        }
    }
    return type;
}

void RegisterPrimitives(CatalogBuilder &builder)
{
    for (const auto &meta : ui::kControlMetas) {
        if (!meta.Has(ui::ControlFlags::ScenePrimitive)) {
            continue;
        }
        builder.AddPrimitive({meta.kind, NativeContourKind(meta.kind)});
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

    for (const auto &meta : ui::kControlMetas) {
        if (!meta.Has(ui::ControlFlags::ScenePrimitive) || meta.catalog_symbol_id == 0) {
            continue;
        }
        builder.AddType(BuildTypeFromMeta(meta));
    }

    // Legacy runtime DSL "Button" alias (Card + embedded Text label)
    TypeDescriptor button;
    button.key = {ModuleId{"Prism.Controls"}, StableSymbolId{114}};
    button.name = "Button";
    button.kind = Kind::Card;
    button.allows_children = false;
    button.label_type = TypeKey{ModuleId{"Prism.Controls"}, StableSymbolId{113}};
    AppendMaskProperties(
        button,
        ui::prop_groups::ContainerProps() | PropertyMask::Bit(DslProperty::Text) |
            PropertyMask::Bit(DslProperty::Action) | PropertyMask::Bit(DslProperty::Foreground) |
            PropertyMask::Bit(DslProperty::Font) | PropertyMask::Bit(DslProperty::LineHeight));
    button.positional.push_back(NativePropertyKey(DslProperty::Text));
    button.positional.push_back(NativePropertyKey(DslProperty::Action));
    builder.AddType(std::move(button));

    PropertyDescriptor mount;
    mount.key = {ModuleId{"Prism.Controls"}, StableSymbolId{1001}};
    mount.name = "component";
    mount.type = DslValueType::String;
    mount.stored_type = StoredValueType::String;
    mount.sources = SourceBit(ValueSource::Literal);
    mount.string_limit = 128;
    mount.allow_empty = false;
    builder.AddProperty(mount);

    TypeDescriptor slot;
    slot.key = {ModuleId{"Prism.Controls"}, StableSymbolId{128}};
    slot.name = "Slot";
    slot.kind = Kind::Card;
    slot.allows_children = true;
    slot.default_spacing = 8.0;
    slot.lowering = TypeLowering::Slot;
    slot.slot_component = mount.key;
    AppendMaskProperties(slot, ui::prop_groups::ContainerProps());
    slot.properties.push_back(mount.key);
    slot.required_properties.push_back(mount.key);
    builder.AddType(std::move(slot));
}

} // namespace prism::runtime
