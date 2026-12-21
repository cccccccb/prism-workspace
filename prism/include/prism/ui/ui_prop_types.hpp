#pragma once

#include "prism/ui/ui_enums.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace prism::ui {

enum class InterpolatorKind : std::uint8_t {
    None = 0,
    Scalar,
    Color,
};

enum class PropFlags : std::uint32_t {
    None = 0,
    SceneBound = 1U << 0U,
    LumenDsl = 1U << 1U,
    Themeable = 1U << 2U,
    GradientCapable = 1U << 3U,
    Patchable = 1U << 4U,
    StateOverridable = 1U << 5U,
    Animatable = 1U << 6U,
    LiteralOnly = 1U << 7U,
    ModifierDefault = 1U << 8U,
    AffectsInput = 1U << 9U,
    ForbiddenOnDecorative = 1U << 10U,
    PresentationProp = 1U << 11U,
    VisualOnlyTransform = 1U << 12U,
    LegacyTextType = 1U << 13U,
    ResourceStored = 1U << 14U,
    OmitNoneEnumInCatalog = 1U << 15U,
};

constexpr PropFlags operator|(PropFlags lhs, PropFlags rhs) noexcept
{
    return static_cast<PropFlags>(static_cast<std::uint32_t>(lhs) |
                                  static_cast<std::uint32_t>(rhs));
}

constexpr bool HasFlag(PropFlags value, PropFlags flag) noexcept
{
    return (static_cast<std::uint32_t>(value) & static_cast<std::uint32_t>(flag)) != 0U;
}

struct PropMeta {
    PropId id{PropId::Width};
    std::string_view dsl_name;
    std::string_view runtime_name;
    ValueType value_type{ValueType::Number};
    EnumDomain enum_domain{EnumDomain::None};
    DirtyFlags dirty{DirtyFlags::None};
    ImpactFlags impact{ImpactFlags::None};
    PropFlags flags{PropFlags::None};
    InterpolatorKind interpolator{InterpolatorKind::None};
    double min_value{0.0};
    double max_value{16384.0};
    bool allow_zero{true};
    bool allow_empty{true};
    std::size_t string_limit{0};

    constexpr std::string_view RuntimeName() const noexcept
    {
        return runtime_name.empty() ? dsl_name : runtime_name;
    }

    constexpr bool Has(PropFlags flag) const noexcept
    {
        return HasFlag(flags, flag);
    }
};

struct PropAlias {
    std::string_view alias;
    PropId target;
};

struct PropShorthand {
    std::string_view alias;
    std::array<PropId, 2> targets;
};

namespace prop_flags {
inline constexpr PropFlags kSceneDsl = PropFlags::SceneBound | PropFlags::LumenDsl;
inline constexpr PropFlags kScenePatch = kSceneDsl | PropFlags::Patchable;
inline constexpr PropFlags kSceneThemePatch = kScenePatch | PropFlags::Themeable;
inline constexpr PropFlags kViewportProp =
    PropFlags::SceneBound | PropFlags::Themeable | PropFlags::Patchable;
inline constexpr PropFlags kAnimPaint = kSceneThemePatch | PropFlags::StateOverridable |
                                        PropFlags::Animatable | PropFlags::PresentationProp;
inline constexpr PropFlags kTransform = kAnimPaint | PropFlags::VisualOnlyTransform;
} // namespace prop_flags

namespace prop_spec {

constexpr PropMeta Num(PropId id, std::string_view name, DirtyFlags dirty, ImpactFlags impact,
                       PropFlags flags, double min_v = 0.0, double max_v = 16384.0,
                       bool allow_zero = true,
                       InterpolatorKind interp = InterpolatorKind::None) noexcept
{
    return {id,
            name,
            {},
            ValueType::Number,
            EnumDomain::None,
            dirty,
            impact,
            flags,
            interp,
            min_v,
            max_v,
            allow_zero,
            true,
            0};
}

constexpr PropMeta Color(PropId id, std::string_view name, PropFlags flags,
                         InterpolatorKind interp = InterpolatorKind::None) noexcept
{
    return {id,
            name,
            {},
            ValueType::Color,
            EnumDomain::None,
            DirtyFlags::Paint,
            ImpactFlags::PaintOnly,
            flags,
            interp,
            0.0,
            16384.0,
            true,
            true,
            0};
}

constexpr PropMeta Bool(PropId id, std::string_view name, DirtyFlags dirty, ImpactFlags impact,
                        PropFlags flags) noexcept
{
    return {id, name, {}, ValueType::Bool, EnumDomain::None, dirty, impact, flags};
}

constexpr PropMeta Enum(PropId id, std::string_view name, EnumDomain domain, DirtyFlags dirty,
                        ImpactFlags impact, PropFlags flags) noexcept
{
    return {id, name, {}, ValueType::Enum, domain, dirty, impact, flags};
}

constexpr PropMeta Str(PropId id, std::string_view name, std::string_view rt_name, ValueType vtype,
                       DirtyFlags dirty, ImpactFlags impact, PropFlags flags,
                       bool allow_empty = true, std::size_t limit = 0,
                       EnumDomain domain = EnumDomain::None) noexcept
{
    return {
        id,  name,    rt_name, vtype,       domain, dirty, impact, flags, InterpolatorKind::None,
        0.0, 16384.0, true,    allow_empty, limit};
}

} // namespace prop_spec

} // namespace prism::ui
