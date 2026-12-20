#include "scene_p.hpp"

#include <string>
#include <string_view>

namespace prism::runtime {
static OverflowMode ParseOverflowMode(std::string_view name) noexcept
{
    return name == "clip" ? OverflowMode::Clip : OverflowMode::Visible;
}

static std::string OverflowModeName(OverflowMode mode)
{
    return mode == OverflowMode::Clip ? "clip" : "visible";
}

static InputShapeMode ParseInputShapeMode(std::string_view name) noexcept
{
    return name == "bounds" ? InputShapeMode::Bounds : InputShapeMode::Visible;
}

static std::string InputShapeModeName(InputShapeMode mode)
{
    return mode == InputShapeMode::Bounds ? "bounds" : "visible";
}

static ScrollPart ParseScrollPart(std::string_view name) noexcept
{
    if (name == "track") {
        return ScrollPart::Track;
    }
    if (name == "thumb") {
        return ScrollPart::Thumb;
    }
    return ScrollPart::None;
}

static std::string ScrollPartName(ScrollPart part)
{
    if (part == ScrollPart::Track) {
        return "track";
    }
    if (part == ScrollPart::Thumb) {
        return "thumb";
    }
    return {};
}

static SliderPart ParseSliderPart(std::string_view name) noexcept
{
    if (name == "track") {
        return SliderPart::Track;
    }
    if (name == "fill") {
        return SliderPart::Fill;
    }
    if (name == "thumb") {
        return SliderPart::Thumb;
    }
    return SliderPart::None;
}

static std::string SliderPartName(SliderPart part)
{
    if (part == SliderPart::Track) {
        return "track";
    }
    if (part == SliderPart::Fill) {
        return "fill";
    }
    if (part == SliderPart::Thumb) {
        return "thumb";
    }
    return {};
}

void Scene::ApplyCachedProperty(Node &node, DslProperty id, const PropertyValue &value)
{
    auto &content = node.EditContent();

    switch (id) {
    case DslProperty::TooltipFor:
        content.tooltip_for = std::get<std::string>(value);
        break;
    case DslProperty::TooltipDelayMs:
        content.tooltip_delay_ms = std::get<double>(value);
        break;
    case DslProperty::HoverAction:
        content.hover_action = std::get<std::string>(value);
        break;
    case DslProperty::PopupFor:
        content.popup_for = std::get<std::string>(value);
        break;
    case DslProperty::ScrollSpeed:
        content.scroll_speed = std::get<double>(value);
        break;
    case DslProperty::ScrollPart:
        content.scroll_part = ParseScrollPart(std::get<std::string>(value));
        break;
    case DslProperty::Minimum:
        content.number_domain.minimum = std::get<double>(value);
        break;
    case DslProperty::Maximum:
        content.number_domain.maximum = std::get<double>(value);
        break;
    case DslProperty::Step:
        content.number_domain.step = std::get<double>(value);
        break;
    case DslProperty::SliderPart:
        content.slider_part = ParseSliderPart(std::get<std::string>(value));
        break;
    case DslProperty::SelectedKey:
        if (content.selected_key != std::get<std::string>(value)) {
            ++node.runtime.control_revision;
        }
        content.selected_key = std::get<std::string>(value);
        break;
    case DslProperty::OptionKey:
        content.option_key = std::get<std::string>(value);
        break;
    case DslProperty::TranslateX:
        content.presentation.translate_x = std::get<double>(value);
        break;
    case DslProperty::TranslateY:
        content.presentation.translate_y = std::get<double>(value);
        break;
    case DslProperty::ScaleX:
        content.presentation.scale_x = std::get<double>(value);
        break;
    case DslProperty::ScaleY:
        content.presentation.scale_y = std::get<double>(value);
        break;
    case DslProperty::OriginX:
        content.presentation.origin_x = std::get<double>(value);
        break;
    case DslProperty::OriginY:
        content.presentation.origin_y = std::get<double>(value);
        break;
    case DslProperty::Opacity:
        content.presentation.opacity = std::get<double>(value);
        break;
    case DslProperty::MinViewportWidth:
        content.style.min_viewport_width = std::get<double>(value);
        break;
    case DslProperty::MaxViewportWidth:
        content.style.max_viewport_width = std::get<double>(value);
        break;
    case DslProperty::MinViewportHeight:
        content.style.min_viewport_height = std::get<double>(value);
        break;
    case DslProperty::MaxViewportHeight:
        content.style.max_viewport_height = std::get<double>(value);
        break;
    case DslProperty::Enabled:
        content.enabled = std::get<bool>(value);
        break;
    case DslProperty::Visible:
        content.style.visible = std::get<bool>(value);
        break;
    case DslProperty::Width:
        content.style.width = std::get<double>(value);
        break;
    case DslProperty::Height:
        content.style.height = std::get<double>(value);
        break;
    case DslProperty::X:
        content.style.x = std::get<double>(value);
        break;
    case DslProperty::Y:
        content.style.y = std::get<double>(value);
        break;
    case DslProperty::LineHeight:
        content.style.line_height = std::get<double>(value);
        break;
    case DslProperty::Font:
        content.style.font_size = std::get<double>(value);
        break;
    case DslProperty::Spacing:
        content.style.spacing = std::get<double>(value);
        break;
    case DslProperty::Padding:
        content.style.padding = std::get<double>(value);
        break;
    case DslProperty::Radius:
        content.style.radius = std::get<double>(value);
        break;
    case DslProperty::Background:
        content.style.background = std::get<contracts::Color>(value);
        content.style.background_gradient.reset();
        break;
    case DslProperty::Foreground:
        content.style.foreground = std::get<contracts::Color>(value);
        break;
    case DslProperty::Clip:
        content.style.clip = std::get<bool>(value);
        break;
    case DslProperty::Text: {
        const auto &next_text = std::get<std::string>(value);
        if ((content.kind == Kind::TextField || content.kind == Kind::TextArea) &&
            node.runtime.editor.Text() != next_text) {
            node.runtime.editor.Assign(next_text);
        }
        content.text = next_text;
        break;
    }
    case DslProperty::Placeholder:
        content.placeholder = std::get<std::string>(value);
        break;
    case DslProperty::PlaceholderColor:
        content.style.placeholder_color = std::get<contracts::Color>(value);
        break;
    case DslProperty::Action:
        content.action = std::get<std::string>(value);
        break;
    case DslProperty::Align:
        content.style.align = std::get<std::string>(value);
        break;
    case DslProperty::Justify:
        content.style.justify = std::get<std::string>(value);
        break;
    case DslProperty::Anchor:
        content.style.anchor = std::get<std::string>(value);
        break;
    case DslProperty::Overflow:
        content.style.overflow = ParseOverflowMode(std::get<std::string>(value));
        break;
    case DslProperty::Flex:
        content.style.flex = std::get<double>(value);
        break;
    case DslProperty::Inset:
        content.style.inset = std::get<double>(value);
        break;
    case DslProperty::PaddingX:
        content.style.padding_x = std::get<double>(value);
        break;
    case DslProperty::PaddingY:
        content.style.padding_y = std::get<double>(value);
        break;
    case DslProperty::BorderWidth:
        content.style.border_width = std::get<double>(value);
        break;
    case DslProperty::BorderColor:
        content.style.border_color = std::get<contracts::Color>(value);
        content.style.border_gradient.reset();
        break;
    case DslProperty::ShadowBlur:
        content.style.shadow_blur = std::get<double>(value);
        break;
    case DslProperty::ShadowX:
        content.style.shadow_x = std::get<double>(value);
        break;
    case DslProperty::ShadowY:
        content.style.shadow_y = std::get<double>(value);
        break;
    case DslProperty::ShadowSpread:
        content.style.shadow_spread = std::get<double>(value);
        break;
    case DslProperty::ShadowStyle:
        content.style.shadow_style = std::get<std::string>(value) == "outer"
                                         ? contracts::ShadowStyle::Outer
                                         : contracts::ShadowStyle::Normal;
        break;
    case DslProperty::ShadowColor:
        content.style.shadow_color = std::get<contracts::Color>(value);
        content.style.shadow_gradient.reset();
        break;
    case DslProperty::InnerShadowBlur:
        content.style.inner_shadow_blur = std::get<double>(value);
        break;
    case DslProperty::InnerShadowY:
        content.style.inner_shadow_y = std::get<double>(value);
        break;
    case DslProperty::InnerShadowColor:
        content.style.inner_shadow_color = std::get<contracts::Color>(value);
        break;
    case DslProperty::BackdropBlur:
        content.style.backdrop_blur = std::get<double>(value);
        break;
    case DslProperty::Material:
        content.style.material = std::get<std::string>(value);
        break;
    case DslProperty::InputShape:
        content.style.input_shape = ParseInputShapeMode(std::get<std::string>(value));
        break;
    case DslProperty::Icon:
        content.icon = std::get<std::string>(value);
        break;
    case DslProperty::Value:
        if (content.kind == Kind::Slider && content.value != std::get<double>(value)) {
            ++node.runtime.control_revision;
        }
        content.value = std::get<double>(value);
        break;
    case DslProperty::Checked:
        if (content.checked != std::get<bool>(value)) {
            ++node.runtime.control_revision;
        }
        content.checked = std::get<bool>(value);
        break;
    case DslProperty::ImageFit: {
        const auto &name = std::get<std::string>(value);
        content.style.image_fit = name == "contain" ? contracts::ImageFit::Contain
                                  : name == "cover" ? contracts::ImageFit::Cover
                                                    : contracts::ImageFit::Fill;
        break;
    }
    case DslProperty::Source:
        content.image = std::get<contracts::ResourceId>(value);
        content.image_ready = false;
        content.intrinsic_size = {};
        break;
    }
}

PropertyValue Scene::CurrentProperty(const Node &node, DslProperty id) const
{
    const auto &content = node.Content();

    switch (id) {
    case DslProperty::TooltipFor:
        return content.tooltip_for;
    case DslProperty::TooltipDelayMs:
        return content.tooltip_delay_ms;
    case DslProperty::HoverAction:
        return content.hover_action;
    case DslProperty::PopupFor:
        return content.popup_for;
    case DslProperty::ScrollSpeed:
        return content.scroll_speed;
    case DslProperty::ScrollPart:
        return ScrollPartName(content.scroll_part);
    case DslProperty::Minimum:
        return content.number_domain.minimum;
    case DslProperty::Maximum:
        return content.number_domain.maximum;
    case DslProperty::Step:
        return content.number_domain.step;
    case DslProperty::SliderPart:
        return SliderPartName(content.slider_part);
    case DslProperty::SelectedKey:
        return content.selected_key;
    case DslProperty::OptionKey:
        return content.option_key;
    case DslProperty::TranslateX:
        return content.presentation.translate_x;
    case DslProperty::TranslateY:
        return content.presentation.translate_y;
    case DslProperty::ScaleX:
        return content.presentation.scale_x;
    case DslProperty::ScaleY:
        return content.presentation.scale_y;
    case DslProperty::OriginX:
        return content.presentation.origin_x;
    case DslProperty::OriginY:
        return content.presentation.origin_y;
    case DslProperty::Opacity:
        return content.presentation.opacity;
    case DslProperty::MinViewportWidth:
        return content.style.min_viewport_width;
    case DslProperty::MaxViewportWidth:
        return content.style.max_viewport_width;
    case DslProperty::MinViewportHeight:
        return content.style.min_viewport_height;
    case DslProperty::MaxViewportHeight:
        return content.style.max_viewport_height;
    case DslProperty::Enabled:
        return content.enabled;
    case DslProperty::Visible:
        return content.style.visible;
    case DslProperty::Width:
        return content.style.width;
    case DslProperty::Height:
        return content.style.height;
    case DslProperty::X:
        return content.style.x.value_or(0.0);
    case DslProperty::Y:
        return content.style.y.value_or(0.0);
    case DslProperty::LineHeight:
        return content.style.line_height;
    case DslProperty::Font:
        return content.style.font_size;
    case DslProperty::Spacing:
        return content.style.spacing;
    case DslProperty::Padding:
        return content.style.padding;
    case DslProperty::Material:
        return content.style.material;
    case DslProperty::InputShape:
        return InputShapeModeName(content.style.input_shape);
    case DslProperty::InnerShadowY:
        return content.style.inner_shadow_y;
    case DslProperty::Radius:
        return content.style.radius;
    case DslProperty::Background:
        return content.style.background;
    case DslProperty::Foreground:
        return content.style.foreground;
    case DslProperty::Clip:
        return content.style.clip;
    case DslProperty::Text:
        return content.text;
    case DslProperty::Placeholder:
        return content.placeholder;
    case DslProperty::PlaceholderColor:
        return content.style.placeholder_color.value_or(contracts::Color{0, 0, 0, 0});
    case DslProperty::Action:
        return content.action;
    case DslProperty::Source:
        return content.image;
    case DslProperty::Align:
        return content.style.align;
    case DslProperty::Justify:
        return content.style.justify;
    case DslProperty::Anchor:
        return content.style.anchor;
    case DslProperty::Overflow:
        return OverflowModeName(content.style.overflow);
    case DslProperty::Flex:
        return content.style.flex;
    case DslProperty::Inset:
        return content.style.inset;
    case DslProperty::PaddingX:
        return content.style.padding_x;
    case DslProperty::PaddingY:
        return content.style.padding_y;
    case DslProperty::BorderWidth:
        return content.style.border_width;
    case DslProperty::BorderColor:
        return content.style.border_color;
    case DslProperty::ShadowBlur:
        return content.style.shadow_blur;
    case DslProperty::ShadowX:
        return content.style.shadow_x;
    case DslProperty::ShadowY:
        return content.style.shadow_y;
    case DslProperty::ShadowSpread:
        return content.style.shadow_spread;
    case DslProperty::ShadowStyle:
        return std::string(content.style.shadow_style == contracts::ShadowStyle::Outer ? "outer"
                                                                                       : "normal");
    case DslProperty::ShadowColor:
        return content.style.shadow_color;
    case DslProperty::InnerShadowBlur:
        return content.style.inner_shadow_blur;
    case DslProperty::InnerShadowColor:
        return content.style.inner_shadow_color;
    case DslProperty::BackdropBlur:
        return content.style.backdrop_blur;
    case DslProperty::Icon:
        return content.icon;
    case DslProperty::Value:
        return content.value;
    case DslProperty::Checked:
        return content.checked;
    case DslProperty::ImageFit:
        return std::string(content.style.image_fit == contracts::ImageFit::Cover     ? "cover"
                           : content.style.image_fit == contracts::ImageFit::Contain ? "contain"
                                                                                     : "fill");
    default: {
        const auto found = content.authored.Values().find(id);
        if (found != content.authored.Values().end()) {
            return found->second;
        }
        const auto *spec = FindProperty(id);
        if (spec->stored_type == StoredValueType::String) {
            return std::string{};
        }
        if (spec->stored_type == StoredValueType::Color) {
            return contracts::Color{0, 0, 0, 0};
        }
        if (spec->stored_type == StoredValueType::Boolean) {
            return false;
        }
        return 0.0;
    }
    }
    return {};
}

} // namespace prism::runtime
