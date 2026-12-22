#pragma once

#include "prism/ui/ui_prop_types.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace prism::ui {

namespace detail_props {
using prop_flags::kAnimPaint;
using prop_flags::kSceneDsl;
using prop_flags::kScenePatch;
using prop_flags::kSceneThemePatch;
using prop_flags::kTransform;
using prop_flags::kViewportProp;
using prop_spec::Bool;
using prop_spec::Color;
using prop_spec::Enum;
using prop_spec::Num;
using prop_spec::Str;
} // namespace detail_props

inline constexpr std::array<PropMeta, kPropCount> kPropMetas = {{
    detail_props::Num(PropId::Width, "width", DirtyFlags::Layout, ImpactFlags::FullLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::Height, "height", DirtyFlags::Layout, ImpactFlags::FullLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::X, "x", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch, -16384.0, 16384.0),
    detail_props::Num(PropId::Y, "y", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch, -16384.0, 16384.0),
    detail_props::Num(PropId::Flex, "flex", DirtyFlags::Layout, ImpactFlags::FullLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::Spacing, "spacing", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::Padding, "padding", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::PaddingX, "paddingX", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::PaddingY, "paddingY", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::Inset, "inset", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch),
    detail_props::Num(PropId::Columns, "columns", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kScenePatch, 0.0, 256.0),
    detail_props::Num(PropId::RowHeight, "rowHeight", DirtyFlags::Layout, ImpactFlags::LocalLayout,
                      detail_props::kScenePatch, 0.0, 4096.0),
    detail_props::Num(PropId::CornerRadius, "cornerRadius", DirtyFlags::Paint,
                      ImpactFlags::PaintOnly, detail_props::kAnimPaint, 0.0, 256.0, true,
                      InterpolatorKind::Scalar),
    detail_props::Bool(PropId::Clip, "clip", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                       detail_props::kScenePatch | PropFlags::ModifierDefault),
    detail_props::Enum(PropId::Align, "align", EnumDomain::Align, DirtyFlags::Layout,
                       ImpactFlags::LocalLayout, detail_props::kScenePatch),
    detail_props::Enum(PropId::Justify, "justify", EnumDomain::Justify, DirtyFlags::Layout,
                       ImpactFlags::LocalLayout, detail_props::kScenePatch),
    detail_props::Enum(PropId::Anchor, "anchor", EnumDomain::Anchor, DirtyFlags::Layout,
                       ImpactFlags::LocalLayout, detail_props::kScenePatch),
    detail_props::Enum(PropId::Overflow, "overflow", EnumDomain::Overflow, DirtyFlags::Paint,
                       ImpactFlags::PaintOnly, detail_props::kScenePatch),
    detail_props::Color(PropId::Background, "background",
                        detail_props::kAnimPaint | PropFlags::GradientCapable,
                        InterpolatorKind::Color),
    detail_props::Color(PropId::Foreground, "foreground", detail_props::kAnimPaint,
                        InterpolatorKind::Color),
    detail_props::Num(PropId::BorderWidth, "borderWidth", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kAnimPaint, 0.0, 16384.0, true, InterpolatorKind::Scalar),
    detail_props::Color(PropId::BorderColor, "borderColor",
                        detail_props::kAnimPaint | PropFlags::GradientCapable,
                        InterpolatorKind::Color),
    detail_props::Num(PropId::ShadowBlur, "shadowBlur", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::PresentationProp),
    detail_props::Num(PropId::ShadowX, "shadowX", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::PresentationProp, -16384.0,
                      16384.0),
    detail_props::Num(PropId::ShadowY, "shadowY", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::PresentationProp, -16384.0,
                      16384.0),
    detail_props::Num(PropId::ShadowSpread, "shadowSpread", DirtyFlags::Paint,
                      ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::PresentationProp, -64.0, 64.0),
    detail_props::Enum(PropId::ShadowStyle, "shadowStyle", EnumDomain::ShadowStyle,
                       DirtyFlags::Paint, ImpactFlags::PaintOnly,
                       detail_props::kScenePatch | PropFlags::PresentationProp),
    detail_props::Color(PropId::ShadowColor, "shadowColor",
                        detail_props::kSceneThemePatch | PropFlags::GradientCapable |
                            PropFlags::PresentationProp),
    detail_props::Num(PropId::InnerShadowBlur, "innerShadowBlur", DirtyFlags::Paint,
                      ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::PresentationProp),
    detail_props::Num(
        PropId::InnerShadowY, "innerShadowY", DirtyFlags::Paint, ImpactFlags::PaintOnly,
        detail_props::kSceneThemePatch | PropFlags::PresentationProp, -16384.0, 16384.0),
    detail_props::Color(PropId::InnerShadowColor, "innerShadowColor",
                        detail_props::kSceneThemePatch | PropFlags::PresentationProp),
    detail_props::Num(PropId::BackdropBlur, "backdropBlur", DirtyFlags::Composite,
                      ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::ForbiddenOnDecorative |
                          PropFlags::PresentationProp,
                      0.0, 48.0),
    detail_props::Str(PropId::Material, "material", {}, ValueType::String,
                      DirtyFlags::Paint | DirtyFlags::Composite, ImpactFlags::PaintOnly,
                      detail_props::kSceneDsl | PropFlags::LiteralOnly |
                          PropFlags::ForbiddenOnDecorative | PropFlags::PresentationProp),
    detail_props::Enum(PropId::InputShape, "inputShape", EnumDomain::InputShape,
                       DirtyFlags::Composite, ImpactFlags::InputGeometry,
                       detail_props::kScenePatch | PropFlags::ForbiddenOnDecorative),
    detail_props::Num(PropId::Font, "font", DirtyFlags::Layout | DirtyFlags::Paint,
                      ImpactFlags::LocalLayout, detail_props::kSceneThemePatch, 0.0, 16384.0,
                      false),
    detail_props::Num(PropId::LineHeight, "lineHeight", DirtyFlags::Layout | DirtyFlags::Paint,
                      ImpactFlags::LocalLayout, detail_props::kSceneThemePatch, 0.0, 512.0),
    detail_props::Str(PropId::Text, "text", {}, ValueType::String,
                      DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::LocalLayout,
                      detail_props::kScenePatch | PropFlags::LegacyTextType),
    detail_props::Str(PropId::Placeholder, "placeholder", {}, ValueType::String, DirtyFlags::Paint,
                      ImpactFlags::PaintOnly,
                      detail_props::kScenePatch | PropFlags::LegacyTextType),
    detail_props::Color(PropId::PlaceholderColor, "placeholderColor",
                        detail_props::kSceneThemePatch | PropFlags::PresentationProp),
    detail_props::Str(PropId::Icon, "icon", {}, ValueType::Icon, DirtyFlags::Paint,
                      ImpactFlags::PaintOnly, detail_props::kScenePatch, true, 256,
                      EnumDomain::Icon),
    detail_props::Str(PropId::Source, "src", "source", ValueType::Asset,
                      DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kSceneDsl | PropFlags::ResourceStored),
    detail_props::Enum(PropId::ImageFit, "fit", EnumDomain::ImageFit, DirtyFlags::Paint,
                       ImpactFlags::PaintOnly, detail_props::kScenePatch),
    detail_props::Num(PropId::Value, "value", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::Animatable, -1e12, 1e12, true,
                      InterpolatorKind::Scalar),
    detail_props::Bool(PropId::Checked, "checked", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                       detail_props::kScenePatch),
    detail_props::Bool(PropId::Visible, "visible",
                       DirtyFlags::Layout | DirtyFlags::Paint | DirtyFlags::Composite,
                       ImpactFlags::FullLayout | ImpactFlags::InputGeometry,
                       detail_props::kScenePatch | PropFlags::AffectsInput),
    detail_props::Bool(PropId::Enabled, "enabled", DirtyFlags::Paint,
                       ImpactFlags::PaintOnly | ImpactFlags::InputGeometry,
                       detail_props::kScenePatch | PropFlags::AffectsInput),
    detail_props::Str(PropId::SelectedKey, "selectedKey", {}, ValueType::String, DirtyFlags::Paint,
                      ImpactFlags::PaintOnly | ImpactFlags::InputGeometry,
                      detail_props::kScenePatch, true, 128),
    detail_props::Str(PropId::OptionKey, "optionKey", "key", ValueType::String, DirtyFlags::None,
                      ImpactFlags::InputGeometry,
                      detail_props::kScenePatch | PropFlags::LiteralOnly, false, 128),
    detail_props::Num(PropId::Minimum, "minimum", DirtyFlags::None, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::LiteralOnly, -1e12, 1e12),
    detail_props::Num(PropId::Maximum, "maximum", DirtyFlags::None, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::LiteralOnly, -1e12, 1e12),
    detail_props::Num(PropId::Step, "step", DirtyFlags::None, ImpactFlags::InputGeometry,
                      detail_props::kSceneThemePatch | PropFlags::LiteralOnly, 0.0, 2e12),
    detail_props::Enum(PropId::SliderPart, "sliderPart", EnumDomain::SliderPart, DirtyFlags::None,
                       ImpactFlags::PaintOnly,
                       detail_props::kScenePatch | PropFlags::LiteralOnly |
                           PropFlags::OmitNoneEnumInCatalog),
    detail_props::Num(PropId::ScrollSpeed, "scrollSpeed", DirtyFlags::None,
                      ImpactFlags::InputGeometry, detail_props::kSceneThemePatch, 0.1, 32.0),
    detail_props::Enum(PropId::ScrollPart, "scrollPart", EnumDomain::ScrollPart, DirtyFlags::None,
                       ImpactFlags::PaintOnly,
                       detail_props::kScenePatch | PropFlags::LiteralOnly |
                           PropFlags::OmitNoneEnumInCatalog),
    detail_props::Num(PropId::Opacity, "opacity", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kTransform, 0.0, 1.0, true, InterpolatorKind::Scalar),
    detail_props::Num(PropId::TranslateX, "translateX", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kTransform, -8192.0, 8192.0, true, InterpolatorKind::Scalar),
    detail_props::Num(PropId::TranslateY, "translateY", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kTransform, -8192.0, 8192.0, true, InterpolatorKind::Scalar),
    detail_props::Num(PropId::ScaleX, "scaleX", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kTransform, 0.01, 8.0, false, InterpolatorKind::Scalar),
    detail_props::Num(PropId::ScaleY, "scaleY", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kTransform, 0.01, 8.0, false, InterpolatorKind::Scalar),
    detail_props::Num(PropId::OriginX, "originX", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::StateOverridable |
                          PropFlags::PresentationProp | PropFlags::VisualOnlyTransform,
                      0.0, 1.0),
    detail_props::Num(PropId::OriginY, "originY", DirtyFlags::Paint, ImpactFlags::PaintOnly,
                      detail_props::kSceneThemePatch | PropFlags::StateOverridable |
                          PropFlags::PresentationProp | PropFlags::VisualOnlyTransform,
                      0.0, 1.0),
    detail_props::Str(PropId::Action, "action", {}, ValueType::ActionRef, DirtyFlags::None,
                      ImpactFlags::InputGeometry,
                      detail_props::kScenePatch | PropFlags::AffectsInput |
                          PropFlags::ForbiddenOnDecorative),
    detail_props::Str(PropId::OnEdit, "onEdit", {}, ValueType::ActionRef, DirtyFlags::None,
                      ImpactFlags::InputGeometry, PropFlags::LumenDsl | PropFlags::AffectsInput),
    detail_props::Str(PropId::Tooltip, "tooltip", {}, ValueType::String, DirtyFlags::None,
                      ImpactFlags::SemanticOnly, PropFlags::LumenDsl),
    detail_props::Num(PropId::TooltipDelayMs, "tooltipDelayMs", DirtyFlags::None, ImpactFlags::None,
                      detail_props::kSceneThemePatch, 0.0, 10000.0),
    detail_props::Str(PropId::PopupFor, "for", "popupFor", ValueType::String, DirtyFlags::None,
                      ImpactFlags::FullLayout, detail_props::kSceneDsl | PropFlags::LiteralOnly,
                      false, 128),
    detail_props::Str(PropId::GestureAction, "gestureAction", {}, ValueType::String,
                      DirtyFlags::None, ImpactFlags::InputGeometry, PropFlags::LumenDsl),
    detail_props::Num(PropId::GestureThreshold, "gestureThreshold", DirtyFlags::None,
                      ImpactFlags::InputGeometry, PropFlags::LumenDsl),
    detail_props::Str(PropId::SlotTarget, "slotTarget", {}, ValueType::String, DirtyFlags::None,
                      ImpactFlags::None, PropFlags::None),
    detail_props::Enum(PropId::A11yRole, "a11y.role", EnumDomain::A11yRole, DirtyFlags::None,
                       ImpactFlags::SemanticOnly, PropFlags::LumenDsl),
    detail_props::Str(PropId::A11yLabel, "a11y.label", {}, ValueType::String, DirtyFlags::None,
                      ImpactFlags::SemanticOnly, PropFlags::LumenDsl),
    detail_props::Str(PropId::A11yValue, "a11y.value", {}, ValueType::String, DirtyFlags::None,
                      ImpactFlags::SemanticOnly, PropFlags::LumenDsl),
    detail_props::Bool(PropId::A11ySelected, "a11y.selected", DirtyFlags::None,
                       ImpactFlags::SemanticOnly, PropFlags::LumenDsl),
    detail_props::Bool(PropId::A11yExpose, "a11y.expose", DirtyFlags::None,
                       ImpactFlags::SemanticOnly, PropFlags::LumenDsl),
    detail_props::Str(PropId::StreamId, "stream", {}, ValueType::String, DirtyFlags::Paint,
                      ImpactFlags::PaintOnly, detail_props::kScenePatch),
    detail_props::Str(PropId::OnChange, "onChange", {}, ValueType::ActionRef, DirtyFlags::None,
                      ImpactFlags::InputGeometry, PropFlags::LumenDsl | PropFlags::AffectsInput),
    detail_props::Str(PropId::OnCommit, "onCommit", {}, ValueType::ActionRef, DirtyFlags::None,
                      ImpactFlags::InputGeometry, PropFlags::LumenDsl | PropFlags::AffectsInput),
    detail_props::Str(PropId::OnHover, "onHover", "onHoverEnter", ValueType::ActionRef,
                      DirtyFlags::None, ImpactFlags::InputGeometry,
                      PropFlags::LumenDsl | PropFlags::AffectsInput),
    detail_props::Str(PropId::OnHoverLeave, "onHoverLeave", {}, ValueType::ActionRef,
                      DirtyFlags::None, ImpactFlags::InputGeometry,
                      PropFlags::LumenDsl | PropFlags::AffectsInput),
    detail_props::Num(PropId::MinViewportWidth, "minViewportWidth",
                      DirtyFlags::Layout | DirtyFlags::Paint | DirtyFlags::Composite,
                      ImpactFlags::FullLayout, detail_props::kViewportProp),
    detail_props::Num(PropId::MaxViewportWidth, "maxViewportWidth",
                      DirtyFlags::Layout | DirtyFlags::Paint | DirtyFlags::Composite,
                      ImpactFlags::FullLayout, detail_props::kViewportProp),
    detail_props::Num(PropId::MinViewportHeight, "minViewportHeight",
                      DirtyFlags::Layout | DirtyFlags::Paint | DirtyFlags::Composite,
                      ImpactFlags::FullLayout, detail_props::kViewportProp),
    detail_props::Num(PropId::MaxViewportHeight, "maxViewportHeight",
                      DirtyFlags::Layout | DirtyFlags::Paint | DirtyFlags::Composite,
                      ImpactFlags::FullLayout, detail_props::kViewportProp),
    detail_props::Str(PropId::TooltipFor, "tooltipFor", {}, ValueType::String, DirtyFlags::None,
                      ImpactFlags::FullLayout, PropFlags::SceneBound | PropFlags::LiteralOnly,
                      false, 128),
    detail_props::Str(PropId::FontFamily, "fontFamily", {}, ValueType::String,
                      DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::LocalLayout,
                      detail_props::kScenePatch, true, 128),
    detail_props::Enum(PropId::FontWeight, "fontWeight", EnumDomain::FontWeight,
                       DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::LocalLayout,
                       detail_props::kScenePatch),
    detail_props::Enum(PropId::FontStyle, "fontStyle", EnumDomain::FontStyle,
                       DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::LocalLayout,
                       detail_props::kScenePatch),
    detail_props::Num(PropId::LetterSpacing, "letterSpacing",
                      DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::LocalLayout,
                      detail_props::kSceneThemePatch, -16.0, 64.0),
    detail_props::Enum(PropId::TextAlign, "textAlign", EnumDomain::TextAlign,
                       DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::LocalLayout,
                       detail_props::kScenePatch),
    detail_props::Enum(PropId::TextWrap, "wrap", EnumDomain::TextWrap,
                       DirtyFlags::Layout | DirtyFlags::Paint, ImpactFlags::LocalLayout,
                       detail_props::kScenePatch),
    detail_props::Num(PropId::MaxLines, "maxLines", DirtyFlags::Layout | DirtyFlags::Paint,
                      ImpactFlags::LocalLayout, detail_props::kScenePatch, 0.0, 4096.0),
    detail_props::Bool(PropId::Ellipsis, "ellipsis", DirtyFlags::Layout | DirtyFlags::Paint,
                       ImpactFlags::LocalLayout,
                       detail_props::kScenePatch | PropFlags::ModifierDefault),
    detail_props::Enum(PropId::Placement, "placement", EnumDomain::PopupPlacement,
                       DirtyFlags::Layout | DirtyFlags::Composite, ImpactFlags::FullLayout,
                       detail_props::kScenePatch),
    detail_props::Enum(PropId::AnchorAlign, "anchorAlign", EnumDomain::PopupAnchorAlign,
                       DirtyFlags::Layout | DirtyFlags::Composite, ImpactFlags::FullLayout,
                       detail_props::kScenePatch),
    detail_props::Num(PropId::Gap, "gap", DirtyFlags::Layout | DirtyFlags::Composite,
                      ImpactFlags::FullLayout, detail_props::kSceneThemePatch, 0.0, 256.0),
    detail_props::Enum(PropId::Arrow, "arrow", EnumDomain::PopupArrow,
                       DirtyFlags::Layout | DirtyFlags::Paint | DirtyFlags::Composite,
                       ImpactFlags::FullLayout, detail_props::kSceneDsl | PropFlags::LiteralOnly),
    detail_props::Enum(PropId::DismissPolicy, "dismissPolicy", EnumDomain::DismissPolicy,
                       DirtyFlags::None, ImpactFlags::InputGeometry, detail_props::kScenePatch),
    detail_props::Enum(PropId::Backdrop, "backdrop", EnumDomain::OverlayBackdrop,
                       DirtyFlags::Paint | DirtyFlags::Composite, ImpactFlags::PaintOnly,
                       detail_props::kScenePatch),
}};

inline constexpr std::array<PropAlias, 1> kLumenPropAliases = {{
    {"onClick", PropId::Action},
}};

inline constexpr std::array<PropShorthand, 1> kPropShorthands = {{
    {"scale", {PropId::ScaleX, PropId::ScaleY}},
}};

constexpr const PropMeta &MetaOf(PropId id) noexcept
{
    return kPropMetas[static_cast<std::size_t>(id)];
}

constexpr const PropMeta *FindPropMetaByDslName(std::string_view name) noexcept
{
    for (const auto &alias : kLumenPropAliases) {
        if (alias.alias == name) {
            return &MetaOf(alias.target);
        }
    }
    for (const auto &meta : kPropMetas) {
        if (meta.Has(PropFlags::LumenDsl) && meta.dsl_name == name) {
            return &meta;
        }
    }
    return nullptr;
}

} // namespace prism::ui
