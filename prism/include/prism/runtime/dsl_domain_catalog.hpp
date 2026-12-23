#pragma once
#include "prism/runtime/dsl_value_catalog.hpp"
#include <optional>
#include <string>
#include <vector>

namespace prism::runtime {
using DomainId = CatalogId<struct DslDomainTag>;
using DomainKey = SymbolKey<struct DslDomainKeyTag>;
enum class DomainStrategy {
    LoadInterface,
    LoadBinding,
    LoadComponent,
    Theme,
    ThemeNumber,
    ThemeColor,
    ThemeString,
    ThemeGradient,
    ThemePalette,
    ThemeMaterial,
    ThemeDecoration,
    MotionSet,
    MotionTiming,
    MotionSpring,
    MotionTransition,
    MotionChoreography,
    MotionEnterPose,
    MotionBackgroundPose,
    MotionProjection
};
enum class DomainFieldRole {
    Layout,
    Name,
    BindingType,
    Initial,
    Id,
    Extends,
    Source,
    Phase,
    After,
    Motion,
    IconTheme,
    Value,
    Scheme,
    Polarity,
    Contrast,
    Tint,
    Radius,
    Blur,
    BorderWidth,
    Border,
    ShadowBlur,
    ShadowY,
    Shadow,
    ShadowSpread,
    ShadowStyle,
    AmbientShadowBlur,
    AmbientShadowY,
    AmbientShadowSpread,
    AmbientShadow,
    InnerShadowBlur,
    InnerShadowY,
    InnerShadow,
    InputShape,
    State,
    Shape,
    Enabled,
    DurationMs,
    DelayMs,
    Easing,
    ResponseMs,
    DampingRatio,
    MaxDurationMs,
    ReducedMotion,
    HighlightPhaseSpeed,
    Timing,
    TranslateX,
    TranslateY,
    Scale,
    OriginX,
    OriginY,
    Opacity,
    RotateX,
    Distance
};

struct DomainFieldCase {
    unsigned selector_code{};
    ValueContract contract;
    std::optional<ValueTypeKey> value_type;
};

struct DomainFieldDescriptor {
    std::string name;
    DomainFieldRole role;
    ValueContract contract;
    std::optional<ValueTypeKey> value_type;
    bool required{};
    bool list{};
    std::size_t max_items{};
    std::optional<DomainFieldRole> selector;
    std::vector<DomainFieldCase> cases;
};

struct DomainDescriptor {
    DomainKey key;
    std::string name;
    DomainStrategy strategy;
    bool root{};
    std::vector<DomainFieldDescriptor> fields;
    std::vector<DomainStrategy> children;
    std::size_t max_children{};
    std::vector<DomainFieldRole> positional;
};
} // namespace prism::runtime
