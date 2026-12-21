#include "dsl_native_geometry_p.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/ui/ui_schema.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>
#include <vector>

namespace prism::runtime {
namespace {
using Role = GeometryFieldRole;

std::vector<Kind> ContourKinds()
{
    std::vector<Kind> out;
    for (const auto &meta : ui::kControlMetas) {
        if (meta.Has(ui::ControlFlags::ScenePrimitive) &&
            meta.Has(ui::ControlFlags::SupportsContour)) {
            out.push_back(meta.kind);
        }
    }
    return out;
}

GeometryFieldDescriptor Text(std::string name, Role role, bool required = false)
{
    GeometryFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = required;
    field.contract.type = DslValueType::String;
    field.contract.stored_type = StoredValueType::String;
    field.contract.sources = SourceBit(ValueSource::Literal);
    field.contract.string_limit = 128;
    field.contract.allow_empty = false;
    return field;
}

GeometryFieldDescriptor Number(std::string name, Role role, double minimum, double maximum,
                               bool theme = false)
{
    GeometryFieldDescriptor field;
    field.name = std::move(name);
    field.role = role;
    field.required = true;
    field.contract.min_value = minimum;
    field.contract.max_value = maximum;
    field.contract.sources =
        SourceBit(ValueSource::Literal) | (theme ? SourceBit(ValueSource::Theme) : 0);
    return field;
}

GeometryFieldDescriptor Enum(std::string name, Role role, unsigned symbol,
                             std::optional<std::string> default_value = {})
{
    auto field = Text(std::move(name), role, !default_value);
    field.value_type = ValueTypeKey{{"Prism.Core"}, {symbol}};
    if (default_value) {
        field.contract.default_value = *default_value;
    }
    return field;
}

std::array<GeometryDescriptor, 5> Descriptors()
{
    const auto x =
        Number("x", Role::X, -contracts::ContourCoordinateLimit, contracts::ContourCoordinateLimit);
    const auto y =
        Number("y", Role::Y, -contracts::ContourCoordinateLimit, contracts::ContourCoordinateLimit);
    return {
        {{{{"Prism.Controls"}, {201}},
          "Contour",
          GeometryStrategy::Contour,
          ContourKinds(),
          {Enum("space", Role::Space, 30, "local"), Text("recipe", Role::Recipe)},
          {{{"Prism.Controls"}, {205}}}},
         {{{"Prism.Controls"}, {202}}, "Move", GeometryStrategy::Move, {}, {x, y}, {}},
         {{{"Prism.Controls"}, {203}}, "Line", GeometryStrategy::Line, {}, {x, y}, {}},
         {{{"Prism.Controls"}, {204}},
          "Cubic",
          GeometryStrategy::Cubic,
          {},
          {Number("c1x", Role::Control1X, -8192, 8192), Number("c1y", Role::Control1Y, -8192, 8192),
           Number("c2x", Role::Control2X, -8192, 8192), Number("c2y", Role::Control2Y, -8192, 8192),
           x, y},
          {}},
         {{{"Prism.Controls"}, {205}},
          "attachedPanel",
          GeometryStrategy::AttachedPanel,
          {Kind::Popup, Kind::Menu},
          {Number("radius", Role::Radius, 0, 256, true),
           Number("neckWidth", Role::NeckWidth, 0, 256, true),
           Number("neckHeight", Role::NeckHeight, 0, 48, true),
           Enum("fallback", Role::Fallback, 31), Enum("neckShape", Role::NeckShape, 32, "softTab")},
          {}}}};
}

void RegisterEnum(CatalogBuilder &builder, unsigned symbol, std::string name,
                  std::vector<EnumMemberDescriptor> members)
{
    ValueTypeDescriptor type;
    type.key = {{"Prism.Core"}, {symbol}};
    type.name = std::move(name);
    type.contract = Text({}, Role::Space).contract;
    type.members = std::move(members);
    for (const auto &member : type.members) {
        type.contract.accepted_strings.push_back(std::get<std::string>(member.value));
    }
    builder.AddValueType(std::move(type));
}
} // namespace

bool NativeContourKind(Kind kind)
{
    return ui::IsScenePrimitive(kind) && ui::MetaOf(kind).Has(ui::ControlFlags::SupportsContour);
}

const GeometryDescriptor &NativeGeometryDescriptor(GeometryStrategy strategy)
{
    static const auto descriptors = Descriptors();
    const auto index = static_cast<std::size_t>(strategy);
    if (index >= descriptors.size()) {
        throw std::invalid_argument("Unknown geometry strategy");
    }
    return descriptors[index];
}

void RegisterStandardGeometry(CatalogBuilder &builder)
{
    RegisterEnum(builder, 30, "ContourSpace", {{"local", std::string{"local"}, 0}});
    RegisterEnum(builder, 31, "ContourFallback", {{"detached", std::string{"detached"}, 0}});
    RegisterEnum(builder, 32, "PanelNeckShape",
                 {{"softTab", std::string{"softTab"},
                   static_cast<unsigned>(contracts::PanelNeckShape::SoftTab)},
                  {"roundedTriangle", std::string{"roundedTriangle"},
                   static_cast<unsigned>(contracts::PanelNeckShape::RoundedTriangle)}});
    for (unsigned i = 0; i <= static_cast<unsigned>(GeometryStrategy::AttachedPanel); ++i) {
        builder.AddGeometry(NativeGeometryDescriptor(static_cast<GeometryStrategy>(i)));
    }
}
} // namespace prism::runtime
