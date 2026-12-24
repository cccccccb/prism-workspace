#pragma once

#include "prism/ui/ui_control_schema.hpp"
#include "prism/ui/ui_enums.hpp"
#include "prism/ui/ui_prop_schema.hpp"

#include <cstddef>

namespace prism::ui {

consteval bool DomainHasEntries(EnumDomain domain)
{
    for (const auto &entry : kEnumEntries) {
        if (entry.domain == domain) {
            return true;
        }
    }
    return false;
}

consteval bool ValidatePropSchema()
{
    for (std::size_t i = 0; i < kPropCount; ++i) {
        const auto &meta = kPropMetas[i];
        if (static_cast<std::size_t>(meta.id) != i || meta.dsl_name.empty()) {
            return false;
        }
        if (meta.value_type == ValueType::Enum &&
            (meta.enum_domain == EnumDomain::None || !DomainHasEntries(meta.enum_domain))) {
            return false;
        }
        if (meta.Has(PropFlags::Animatable) && meta.interpolator == InterpolatorKind::None) {
            return false;
        }
        if (meta.min_value > meta.max_value) {
            return false;
        }
        for (std::size_t j = i + 1; j < kPropCount; ++j) {
            if (meta.dsl_name == kPropMetas[j].dsl_name) {
                return false;
            }
            if (meta.Has(PropFlags::SceneBound) && kPropMetas[j].Has(PropFlags::SceneBound) &&
                meta.RuntimeName() == kPropMetas[j].RuntimeName()) {
                return false;
            }
        }
    }
    return true;
}

consteval bool ValidateControlSchema()
{
    for (std::size_t i = 0; i < kControlCount; ++i) {
        const auto &meta = kControlMetas[i];
        if (static_cast<std::size_t>(meta.kind) != i || meta.dsl_name.empty()) {
            return false;
        }
        if (meta.positional_prop && static_cast<std::size_t>(*meta.positional_prop) >= kPropCount) {
            return false;
        }
        for (std::size_t j = i + 1; j < kControlCount; ++j) {
            if (meta.dsl_name == kControlMetas[j].dsl_name) {
                return false;
            }
            if (meta.catalog_symbol_id != 0 &&
                meta.catalog_symbol_id == kControlMetas[j].catalog_symbol_id) {
                return false;
            }
        }
    }
    return true;
}

consteval bool ValidateUiSchema()
{
    return ValidatePropSchema() && ValidateControlSchema();
}

static_assert(ValidateUiSchema(), "Prism UI schema consteval integrity check failed");

constexpr bool KindAllowsStateOverride(ControlKind kind, PropId prop) noexcept
{
    if (!IsScenePrimitive(kind) || static_cast<std::size_t>(prop) >= kPropCount) {
        return false;
    }
    const auto &ctrl = MetaOf(kind);
    const auto &meta = MetaOf(prop);
    if (!ctrl.allowed_properties.Test(prop) || !meta.Has(PropFlags::StateOverridable)) {
        return false;
    }
    if (meta.Has(PropFlags::VisualOnlyTransform) && kind != ControlKind::Visual) {
        return false;
    }
    return true;
}

constexpr bool KindAllowsTransition(ControlKind kind, PropId prop) noexcept
{
    if (!IsScenePrimitive(kind) || static_cast<std::size_t>(prop) >= kPropCount) {
        return false;
    }
    if (kind == ControlKind::Text && prop == PropId::Text) {
        return true;
    }
    const auto &ctrl = MetaOf(kind);
    const auto &meta = MetaOf(prop);
    if (!ctrl.allowed_properties.Test(prop) || !meta.Has(PropFlags::Animatable) ||
        meta.interpolator == InterpolatorKind::None) {
        return false;
    }
    if (meta.Has(PropFlags::VisualOnlyTransform) && kind != ControlKind::Visual) {
        return false;
    }
    return true;
}

} // namespace prism::ui
