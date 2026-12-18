#pragma once

#include "prism/ir/compiled_package_ir.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace prism::lumen {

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
    Icon,
};

struct ControlDescriptor {
    std::string_view name;
    ir::ControlKind kind;
    std::optional<ir::PropId> positional_prop;
    ir::A11yRole default_role;
    bool interactive;
    bool text_input;
    std::uint16_t base_draw_estimate;
};

struct PropDescriptor {
    std::string_view name;
    ir::PropId id;
    ir::ValueType type;
    EnumDomain enum_domain;
    ir::ImpactFlags impact;
    bool animatable;
};

enum class ViewportField : std::uint8_t {
    Width = 0,
    Height,
};

enum class FocusRingProp : std::uint8_t {
    CornerRadius = 0,
    BorderWidth,
    BorderColor,
    Motion,
};

const ControlDescriptor *FindControl(std::string_view name) noexcept;
const ControlDescriptor *DescribeControl(ir::ControlKind kind) noexcept;

const PropDescriptor *FindProp(std::string_view name) noexcept;
const PropDescriptor *DescribeProp(ir::PropId id) noexcept;

std::optional<ir::StateTrigger> FindStateTrigger(std::string_view name) noexcept;
std::optional<ir::RegionPhase> FindRegionPhase(std::string_view name) noexcept;
std::optional<ViewportField> FindViewportField(std::string_view name) noexcept;
std::optional<FocusRingProp> FindFocusRingProp(std::string_view name) noexcept;
std::optional<std::uint32_t> ResolveEnumValue(EnumDomain domain, std::string_view name) noexcept;
std::optional<std::string_view> ResolveEnumName(EnumDomain domain, std::uint32_t value) noexcept;
std::optional<std::uint32_t> FindBuiltinIcon(std::string_view name) noexcept;
std::optional<std::string_view> ResolveBuiltinIconName(std::uint32_t icon_id) noexcept;
std::optional<ir::ValueType> FindBuiltinType(std::string_view name) noexcept;
std::optional<ir::ValueType> InferThemeTokenType(std::string_view name) noexcept;
void ExpandPropShorthand(std::string_view name, std::vector<ir::PropId> &out);

} // namespace prism::lumen
