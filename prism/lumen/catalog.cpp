#include "catalog_p.hpp"

#include <array>
#include <cctype>
#include <cstddef>
#include <string>

namespace prism::lumen {

namespace {

using ir::ControlKind;
using ir::PropId;
using ir::StateTrigger;
using ir::ValueType;

constexpr std::array<ControlDescriptor, ui::kControlCount> BuildControlDescriptors() noexcept
{
    std::array<ControlDescriptor, ui::kControlCount> out{};
    for (std::size_t i = 0; i < ui::kControlCount; ++i) {
        const auto &meta = ui::kControlMetas[i];
        out[i] = ControlDescriptor{meta.dsl_name,
                                   meta.kind,
                                   meta.positional_prop,
                                   meta.default_role,
                                   meta.Has(ui::ControlFlags::Interactive),
                                   meta.Has(ui::ControlFlags::TextInput),
                                   meta.base_draw_estimate};
    }
    return out;
}

constexpr std::array<PropDescriptor, ui::kPropCount> BuildPropDescriptors() noexcept
{
    std::array<PropDescriptor, ui::kPropCount> out{};
    for (std::size_t i = 0; i < ui::kPropCount; ++i) {
        const auto &meta = ui::kPropMetas[i];
        out[i] = PropDescriptor{meta.dsl_name,    meta.id,     meta.value_type,
                                meta.enum_domain, meta.impact, meta.Has(ui::PropFlags::Animatable)};
    }
    return out;
}

constexpr auto kControlDescriptors = BuildControlDescriptors();
constexpr auto kPropDescriptors = BuildPropDescriptors();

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

constexpr std::array<std::pair<std::string_view, FocusRingProp>, 4> kFocusRingProps = {{
    {"cornerRadius", FocusRingProp::CornerRadius},
    {"borderWidth", FocusRingProp::BorderWidth},
    {"borderColor", FocusRingProp::BorderColor},
    {"motion", FocusRingProp::Motion},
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

} // namespace

const ControlDescriptor *FindControl(std::string_view name) noexcept
{
    if (const auto *meta = ui::FindControlMetaByDslName(name)) {
        return &kControlDescriptors[static_cast<std::size_t>(meta->kind)];
    }
    return nullptr;
}

const ControlDescriptor *DescribeControl(ir::ControlKind kind) noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    if (idx < ui::kControlCount && ui::kControlMetas[idx].Has(ui::ControlFlags::LumenDsl)) {
        return &kControlDescriptors[idx];
    }
    return nullptr;
}

const PropDescriptor *FindProp(std::string_view name) noexcept
{
    if (const auto *meta = ui::FindPropMetaByDslName(name)) {
        return &kPropDescriptors[static_cast<std::size_t>(meta->id)];
    }
    return nullptr;
}

const PropDescriptor *DescribeProp(ir::PropId id) noexcept
{
    const auto idx = static_cast<std::size_t>(id);
    if (idx < ui::kPropCount && ui::kPropMetas[idx].Has(ui::PropFlags::LumenDsl)) {
        return &kPropDescriptors[idx];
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

std::optional<FocusRingProp> FindFocusRingProp(std::string_view name) noexcept
{
    for (const auto &[label, prop] : kFocusRingProps) {
        if (label == name) {
            return prop;
        }
    }
    return std::nullopt;
}

std::optional<std::string> NormalizeIconName(std::string_view name)
{
    if (name.empty() || name.size() > 256) {
        return std::nullopt;
    }

    std::string out;
    out.reserve(name.size());
    for (const char ch : name) {
        const auto uch = static_cast<unsigned char>(ch);
        if (ch == '_') {
            out.push_back('-');
        } else if (std::isalnum(uch) != 0 || ch == '-' || ch == '.' || ch == '/' || ch == ':') {
            out.push_back(ch);
        } else {
            return std::nullopt;
        }
    }
    return out;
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
    if (name == "font_ui" || name == "font_mono" || name == "font_serif" ||
        name.starts_with("font_family") || name.ends_with("_family")) {
        return ValueType::String;
    }
    if (name.starts_with("font_") || name.starts_with("line_") || name.starts_with("space_") ||
        name.ends_with("_width") || name.ends_with("_height") || name.ends_with("_size") ||
        name.ends_with("_radius") || name.ends_with("_padding") || name.ends_with("_padding_x") ||
        name.ends_with("_padding_y") || name.ends_with("_inset") || name.ends_with("_gap") ||
        name.ends_with("_spacing") || name.ends_with("_blur") || name.ends_with("_spread") ||
        name.ends_with("_y")) {
        return ValueType::Number;
    }

    return ValueType::Color;
}

void ExpandPropShorthand(std::string_view name, std::vector<ir::PropId> &out)
{
    for (const auto &entry : ui::kPropShorthands) {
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
