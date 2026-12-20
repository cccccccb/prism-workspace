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
    ThemePalette,
    ThemeMaterial,
    ThemeLayout,
    ThemeControls,
    ThemeDecoration,
    ThemeGradient,
    MotionSet,
    MotionTiming,
    MotionTransition,
    MotionTaskPresentation,
    MotionPanelHidden,
    MotionOwnerOpen,
    MotionPanelProjection
};
enum class DomainFieldRole {
    Layout,
    Name,
    BindingType,
    Initial,
    Id,
    Source,
    Phase,
    After,
    Motion,
    IconTheme,
    Value,
    Scheme,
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
    TopbarSurfaceHeight,
    DockSurfaceHeight,
    DockMaxWidth,
    OuterGap,
    InnerGap,
    Hover,
    Focus,
    ToggleKnob,
    FocusWidth,
    ToggleInset,
    ToggleKnobRadius,
    ToggleTrackRadius,
    State,
    Shape,
    Enabled,
    DurationMs,
    Easing,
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
