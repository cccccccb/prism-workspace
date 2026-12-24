#include "property_bindings_p.hpp"
#include "scene_p.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace prism::runtime {

namespace {

using ui::EnumDomain;
using ui::kPropCount;
using ui::kPropMetas;
using ui::MetaOf;
using ui::PropFlags;
using ui::PropId;
using ui::ValueType;

struct UnboundMember {};

template <typename EnumT>
EnumT ParseDomainEnum(EnumDomain domain, std::string_view name, EnumT fallback) noexcept
{
    if (const auto raw = ui::ResolveEnumValue(domain, name)) {
        return static_cast<EnumT>(*raw);
    }
    return fallback;
}

template <typename EnumT>
std::string FormatDomainEnum(EnumDomain domain, EnumT value, bool omit_zero = false)
{
    const auto raw = static_cast<std::uint32_t>(value);
    if (omit_zero && raw == 0U) {
        return {};
    }
    if (const auto name = ui::ResolveEnumName(domain, raw)) {
        return std::string(*name);
    }
    return {};
}

} // namespace

struct Scene::PropertyBinder::Impl {
    using NodeValues = Scene::NodeValues;

    using MemberPointer = std::variant<
        UnboundMember, double Style::*, std::optional<double> Style::*, bool Style::*,
        std::string Style::*, contracts::Color Style::*, std::optional<contracts::Color> Style::*,
        ui::Align Style::*, ui::Justify Style::*, ui::Anchor Style::*, OverflowMode Style::*,
        InputShapeMode Style::*, contracts::ImageFit Style::*, contracts::ShadowStyle Style::*,
        contracts::FontWeight Style::*, contracts::FontSlant Style::*,
        contracts::TextAlign Style::*, contracts::TextWrap Style::*, contracts::TextMotion Style::*,
        ui::PopupPlacement Style::*, ui::PopupAnchorAlign Style::*, ui::PopupArrow Style::*,
        ui::DismissPolicy Style::*, ui::OverlayBackdrop Style::*, double VisualPresentation::*,
        std::string NodeValues::*, double NodeValues::*, bool NodeValues::*,
        contracts::ResourceId NodeValues::*, ScrollPart NodeValues::*, SliderPart NodeValues::*,
        double NumberDomain::*>;

    enum class WriteHook : std::uint8_t {
        None = 0,
        SyncTextEditor,
        ResetImage,
        BumpSliderRevision,
        BumpCheckedRevision,
        BumpSelectedKeyRevision,
    };

    struct PropBinding {
        PropId id{PropId::Width};
        MemberPointer member{UnboundMember{}};
        std::optional<contracts::Gradient> Style::*gradient{nullptr};
        WriteHook hook{WriteHook::None};
    };

    static constexpr std::array<PropBinding, kPropCount> Bindings() noexcept
    {
        return {{
            {PropId::Width, &Style::width},
            {PropId::Height, &Style::height},
            {PropId::X, &Style::x},
            {PropId::Y, &Style::y},
            {PropId::Flex, &Style::flex},
            {PropId::Spacing, &Style::spacing},
            {PropId::Padding, &Style::padding},
            {PropId::PaddingX, &Style::padding_x},
            {PropId::PaddingY, &Style::padding_y},
            {PropId::Inset, &Style::inset},
            {PropId::Columns, &Style::columns},
            {PropId::RowHeight, &Style::row_height},
            {PropId::CornerRadius, &Style::radius},
            {PropId::Clip, &Style::clip},
            {PropId::Align, &Style::align},
            {PropId::Justify, &Style::justify},
            {PropId::Anchor, &Style::anchor},
            {PropId::Overflow, &Style::overflow},
            {PropId::Background, &Style::background, &Style::background_gradient},
            {PropId::Foreground, &Style::foreground},
            {PropId::BorderWidth, &Style::border_width},
            {PropId::BorderColor, &Style::border_color, &Style::border_gradient},
            {PropId::ShadowBlur, &Style::shadow_blur},
            {PropId::ShadowX, &Style::shadow_x},
            {PropId::ShadowY, &Style::shadow_y},
            {PropId::ShadowSpread, &Style::shadow_spread},
            {PropId::ShadowStyle, &Style::shadow_style},
            {PropId::ShadowColor, &Style::shadow_color, &Style::shadow_gradient},
            {PropId::InnerShadowBlur, &Style::inner_shadow_blur},
            {PropId::InnerShadowY, &Style::inner_shadow_y},
            {PropId::InnerShadowColor, &Style::inner_shadow_color},
            {PropId::BackdropBlur, &Style::backdrop_blur},
            {PropId::Material, &Style::material},
            {PropId::InputShape, &Style::input_shape},
            {PropId::Font, &Style::font_size},
            {PropId::LineHeight, &Style::line_height},
            {PropId::Text, &NodeValues::text, nullptr, WriteHook::SyncTextEditor},
            {PropId::Placeholder, &NodeValues::placeholder},
            {PropId::PlaceholderColor, &Style::placeholder_color},
            {PropId::Icon, &NodeValues::icon},
            {PropId::Source, &NodeValues::image, nullptr, WriteHook::ResetImage},
            {PropId::ImageFit, &Style::image_fit},
            {PropId::Value, &NodeValues::value, nullptr, WriteHook::BumpSliderRevision},
            {PropId::Checked, &NodeValues::checked, nullptr, WriteHook::BumpCheckedRevision},
            {PropId::Visible, &Style::visible},
            {PropId::Enabled, &NodeValues::enabled},
            {PropId::SelectedKey, &NodeValues::selected_key, nullptr,
             WriteHook::BumpSelectedKeyRevision},
            {PropId::OptionKey, &NodeValues::option_key},
            {PropId::Minimum, &NumberDomain::minimum},
            {PropId::Maximum, &NumberDomain::maximum},
            {PropId::Step, &NumberDomain::step},
            {PropId::SliderPart, &NodeValues::slider_part},
            {PropId::ScrollSpeed, &NodeValues::scroll_speed},
            {PropId::ScrollPart, &NodeValues::scroll_part},
            {PropId::Opacity, &VisualPresentation::opacity},
            {PropId::TranslateX, &VisualPresentation::translate_x},
            {PropId::TranslateY, &VisualPresentation::translate_y},
            {PropId::ScaleX, &VisualPresentation::scale_x},
            {PropId::ScaleY, &VisualPresentation::scale_y},
            {PropId::OriginX, &VisualPresentation::origin_x},
            {PropId::OriginY, &VisualPresentation::origin_y},
            {PropId::Action, &NodeValues::action},
            {PropId::OnEdit, UnboundMember{}},
            {PropId::Tooltip, UnboundMember{}},
            {PropId::TooltipDelayMs, &NodeValues::tooltip_delay_ms},
            {PropId::PopupFor, &NodeValues::popup_for},
            {PropId::GestureAction, UnboundMember{}},
            {PropId::GestureThreshold, UnboundMember{}},
            {PropId::SlotTarget, UnboundMember{}},
            {PropId::A11yRole, UnboundMember{}},
            {PropId::A11yLabel, UnboundMember{}},
            {PropId::A11yValue, UnboundMember{}},
            {PropId::A11ySelected, UnboundMember{}},
            {PropId::A11yExpose, UnboundMember{}},
            {PropId::StreamId, &NodeValues::stream_id},
            {PropId::OnChange, UnboundMember{}},
            {PropId::OnCommit, UnboundMember{}},
            {PropId::OnHover, UnboundMember{}},
            {PropId::OnHoverLeave, UnboundMember{}},
            {PropId::MinViewportWidth, &Style::min_viewport_width},
            {PropId::MaxViewportWidth, &Style::max_viewport_width},
            {PropId::MinViewportHeight, &Style::min_viewport_height},
            {PropId::MaxViewportHeight, &Style::max_viewport_height},
            {PropId::TooltipFor, &NodeValues::tooltip_for},
            {PropId::FontFamily, &Style::font_family},
            {PropId::FontWeight, &Style::font_weight},
            {PropId::FontStyle, &Style::font_style},
            {PropId::LetterSpacing, &Style::letter_spacing},
            {PropId::TextAlign, &Style::text_align},
            {PropId::TextWrap, &Style::text_wrap},
            {PropId::MaxLines, &Style::max_lines},
            {PropId::Ellipsis, &Style::ellipsis},
            {PropId::Placement, &Style::popup_placement},
            {PropId::AnchorAlign, &Style::popup_anchor_align},
            {PropId::Gap, &Style::popup_gap},
            {PropId::Arrow, &Style::popup_arrow},
            {PropId::DismissPolicy, &Style::dismiss_policy},
            {PropId::Backdrop, &Style::overlay_backdrop},
            {PropId::FitWidth, &Style::fit_width},
            {PropId::FitHeight, &Style::fit_height},
            {PropId::MinWidth, &Style::min_width},
            {PropId::MaxWidth, &Style::max_width},
            {PropId::MinHeight, &Style::min_height},
            {PropId::MaxHeight, &Style::max_height},
            {PropId::TextMotion, &Style::text_motion},
        }};
    }

    static consteval bool BindingTypeMatches(ValueType type, const MemberPointer &member)
    {
        if (std::holds_alternative<UnboundMember>(member)) {
            return true;
        }
        switch (type) {
        case ValueType::Number:
            return std::holds_alternative<double Style::*>(member) ||
                   std::holds_alternative<std::optional<double> Style::*>(member) ||
                   std::holds_alternative<double VisualPresentation::*>(member) ||
                   std::holds_alternative<double NodeValues::*>(member) ||
                   std::holds_alternative<double NumberDomain::*>(member);
        case ValueType::Bool:
            return std::holds_alternative<bool Style::*>(member) ||
                   std::holds_alternative<bool NodeValues::*>(member);
        case ValueType::Color:
            return std::holds_alternative<contracts::Color Style::*>(member) ||
                   std::holds_alternative<std::optional<contracts::Color> Style::*>(member);
        case ValueType::Asset:
            return std::holds_alternative<contracts::ResourceId NodeValues::*>(member);
        case ValueType::String:
        case ValueType::Icon:
        case ValueType::ActionRef:
            return std::holds_alternative<std::string Style::*>(member) ||
                   std::holds_alternative<std::string NodeValues::*>(member);
        case ValueType::Enum:
            return std::holds_alternative<ui::Align Style::*>(member) ||
                   std::holds_alternative<ui::Justify Style::*>(member) ||
                   std::holds_alternative<ui::Anchor Style::*>(member) ||
                   std::holds_alternative<OverflowMode Style::*>(member) ||
                   std::holds_alternative<InputShapeMode Style::*>(member) ||
                   std::holds_alternative<contracts::ImageFit Style::*>(member) ||
                   std::holds_alternative<contracts::ShadowStyle Style::*>(member) ||
                   std::holds_alternative<contracts::FontWeight Style::*>(member) ||
                   std::holds_alternative<contracts::FontSlant Style::*>(member) ||
                   std::holds_alternative<contracts::TextAlign Style::*>(member) ||
                   std::holds_alternative<contracts::TextWrap Style::*>(member) ||
                   std::holds_alternative<contracts::TextMotion Style::*>(member) ||
                   std::holds_alternative<ui::PopupPlacement Style::*>(member) ||
                   std::holds_alternative<ui::PopupAnchorAlign Style::*>(member) ||
                   std::holds_alternative<ui::PopupArrow Style::*>(member) ||
                   std::holds_alternative<ui::DismissPolicy Style::*>(member) ||
                   std::holds_alternative<ui::OverlayBackdrop Style::*>(member) ||
                   std::holds_alternative<ScrollPart NodeValues::*>(member) ||
                   std::holds_alternative<SliderPart NodeValues::*>(member);
        default:
            return false;
        }
    }

    static consteval bool Validate()
    {
        constexpr auto bindings = Bindings();
        for (std::size_t i = 0; i < kPropCount; ++i) {
            const auto &meta = kPropMetas[i];
            const auto &binding = bindings[i];
            if (static_cast<std::size_t>(binding.id) != i) {
                return false;
            }
            const bool bound = !std::holds_alternative<UnboundMember>(binding.member);
            if (meta.Has(PropFlags::SceneBound) != bound) {
                return false;
            }
            if (meta.Has(PropFlags::GradientCapable) != (binding.gradient != nullptr)) {
                return false;
            }
            if (!BindingTypeMatches(meta.value_type, binding.member)) {
                return false;
            }
        }
        return true;
    }

    static const PropBinding &BindingOf(DslProperty id) noexcept
    {
        static constexpr auto kBindings = Bindings();
        return kBindings[static_cast<std::size_t>(id)];
    }

    struct NodeWriter {
        Scene::Node &node;
        NodeValues &content;
        const PropBinding &binding;
        const PropertyValue &value;

        void RunPreWriteHook() const
        {
            switch (binding.hook) {
            case WriteHook::SyncTextEditor: {
                const auto &next_text = std::get<std::string>(value);
                if ((content.kind == Kind::TextField || content.kind == Kind::TextArea) &&
                    node.runtime.editor.Text() != next_text) {
                    node.runtime.editor.Assign(next_text);
                }
                break;
            }
            case WriteHook::BumpSliderRevision:
                if (content.kind == Kind::Slider && content.value != std::get<double>(value)) {
                    ++node.runtime.control_revision;
                }
                break;
            case WriteHook::BumpCheckedRevision:
                if (content.checked != std::get<bool>(value)) {
                    ++node.runtime.control_revision;
                }
                break;
            case WriteHook::BumpSelectedKeyRevision:
                if (content.selected_key != std::get<std::string>(value)) {
                    ++node.runtime.control_revision;
                }
                break;
            case WriteHook::ResetImage:
                content.image_ready = false;
                content.intrinsic_size = {};
                break;
            case WriteHook::None:
                break;
            }
        }

        void operator()(UnboundMember) const
        {
        }

        void operator()(double Style::*ptr) const
        {
            content.style.*ptr = std::get<double>(value);
        }

        void operator()(std::optional<double> Style::*ptr) const
        {
            content.style.*ptr = std::get<double>(value);
        }

        void operator()(bool Style::*ptr) const
        {
            content.style.*ptr = std::get<bool>(value);
        }

        void operator()(std::string Style::*ptr) const
        {
            content.style.*ptr = std::get<std::string>(value);
        }

        void operator()(contracts::Color Style::*ptr) const
        {
            content.style.*ptr = std::get<contracts::Color>(value);
            if (binding.gradient) {
                (content.style.*(binding.gradient)).reset();
            }
        }

        void operator()(std::optional<contracts::Color> Style::*ptr) const
        {
            content.style.*ptr = std::get<contracts::Color>(value);
        }

        void operator()(ui::Align Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(EnumDomain::Align, std::get<std::string>(value),
                                                 ui::Align::Stretch);
        }

        void operator()(ui::Justify Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(EnumDomain::Justify, std::get<std::string>(value),
                                                 ui::Justify::Start);
        }

        void operator()(ui::Anchor Style::*ptr) const
        {
            content.style.*ptr =
                ParseDomainEnum(EnumDomain::Anchor, std::get<std::string>(value), ui::Anchor::Fill);
        }

        void operator()(OverflowMode Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(EnumDomain::Overflow, std::get<std::string>(value),
                                                 OverflowMode::Visible);
        }

        void operator()(InputShapeMode Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(
                EnumDomain::InputShape, std::get<std::string>(value), InputShapeMode::Visible);
        }

        void operator()(contracts::ImageFit Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(EnumDomain::ImageFit, std::get<std::string>(value),
                                                 contracts::ImageFit::Fill);
        }

        void operator()(contracts::ShadowStyle Style::*ptr) const
        {
            content.style.*ptr =
                ParseDomainEnum(EnumDomain::ShadowStyle, std::get<std::string>(value),
                                contracts::ShadowStyle::Normal);
        }

        void operator()(contracts::FontWeight Style::*ptr) const
        {
            content.style.*ptr =
                ParseDomainEnum(EnumDomain::FontWeight, std::get<std::string>(value),
                                contracts::FontWeight::Regular);
        }

        void operator()(contracts::FontSlant Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(
                EnumDomain::FontStyle, std::get<std::string>(value), contracts::FontSlant::Normal);
        }

        void operator()(contracts::TextAlign Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(
                EnumDomain::TextAlign, std::get<std::string>(value), contracts::TextAlign::Start);
        }

        void operator()(contracts::TextWrap Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(EnumDomain::TextWrap, std::get<std::string>(value),
                                                 contracts::TextWrap::None);
        }

        void operator()(contracts::TextMotion Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(
                EnumDomain::TextMotion, std::get<std::string>(value), contracts::TextMotion::None);
        }

        void operator()(ui::PopupPlacement Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(
                EnumDomain::PopupPlacement, std::get<std::string>(value), ui::PopupPlacement::Auto);
        }

        void operator()(ui::PopupAnchorAlign Style::*ptr) const
        {
            content.style.*ptr =
                ParseDomainEnum(EnumDomain::PopupAnchorAlign, std::get<std::string>(value),
                                ui::PopupAnchorAlign::Start);
        }

        void operator()(ui::PopupArrow Style::*ptr) const
        {
            content.style.*ptr = ParseDomainEnum(
                EnumDomain::PopupArrow, std::get<std::string>(value), ui::PopupArrow::None);
        }

        void operator()(ui::DismissPolicy Style::*ptr) const
        {
            content.style.*ptr =
                ParseDomainEnum(EnumDomain::DismissPolicy, std::get<std::string>(value),
                                ui::DismissPolicy::LightDismiss);
        }

        void operator()(ui::OverlayBackdrop Style::*ptr) const
        {
            content.style.*ptr =
                ParseDomainEnum(EnumDomain::OverlayBackdrop, std::get<std::string>(value),
                                ui::OverlayBackdrop::None);
        }

        void operator()(double VisualPresentation::*ptr) const
        {
            content.presentation.*ptr = std::get<double>(value);
        }

        void operator()(std::string NodeValues::*ptr) const
        {
            content.*ptr = std::get<std::string>(value);
        }

        void operator()(double NodeValues::*ptr) const
        {
            content.*ptr = std::get<double>(value);
        }

        void operator()(bool NodeValues::*ptr) const
        {
            content.*ptr = std::get<bool>(value);
        }

        void operator()(contracts::ResourceId NodeValues::*ptr) const
        {
            content.*ptr = std::get<contracts::ResourceId>(value);
        }

        void operator()(ScrollPart NodeValues::*ptr) const
        {
            content.*ptr = ParseDomainEnum(EnumDomain::ScrollPart, std::get<std::string>(value),
                                           ScrollPart::None);
        }

        void operator()(SliderPart NodeValues::*ptr) const
        {
            content.*ptr = ParseDomainEnum(EnumDomain::SliderPart, std::get<std::string>(value),
                                           SliderPart::None);
        }

        void operator()(double NumberDomain::*ptr) const
        {
            content.number_domain.*ptr = std::get<double>(value);
        }
    };

    struct NodeReader {
        const NodeValues &content;

        std::optional<PropertyValue> operator()(UnboundMember) const
        {
            return std::nullopt;
        }

        std::optional<PropertyValue> operator()(double Style::*ptr) const
        {
            return content.style.*ptr;
        }

        std::optional<PropertyValue> operator()(std::optional<double> Style::*ptr) const
        {
            return (content.style.*ptr).value_or(0.0);
        }

        std::optional<PropertyValue> operator()(bool Style::*ptr) const
        {
            return content.style.*ptr;
        }

        std::optional<PropertyValue> operator()(std::string Style::*ptr) const
        {
            return content.style.*ptr;
        }

        std::optional<PropertyValue> operator()(contracts::Color Style::*ptr) const
        {
            return content.style.*ptr;
        }

        std::optional<PropertyValue> operator()(std::optional<contracts::Color> Style::*ptr) const
        {
            return (content.style.*ptr).value_or(contracts::Color{0, 0, 0, 0});
        }

        std::optional<PropertyValue> operator()(ui::Align Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::Align, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(ui::Justify Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::Justify, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(ui::Anchor Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::Anchor, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(OverflowMode Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::Overflow, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(InputShapeMode Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::InputShape, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(contracts::ImageFit Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::ImageFit, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(contracts::ShadowStyle Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::ShadowStyle, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(contracts::FontWeight Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::FontWeight, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(contracts::FontSlant Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::FontStyle, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(contracts::TextAlign Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::TextAlign, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(contracts::TextWrap Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::TextWrap, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(contracts::TextMotion Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::TextMotion, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(ui::PopupPlacement Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::PopupPlacement, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(ui::PopupAnchorAlign Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::PopupAnchorAlign, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(ui::PopupArrow Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::PopupArrow, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(ui::DismissPolicy Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::DismissPolicy, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(ui::OverlayBackdrop Style::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::OverlayBackdrop, content.style.*ptr);
        }

        std::optional<PropertyValue> operator()(double VisualPresentation::*ptr) const
        {
            return content.presentation.*ptr;
        }

        std::optional<PropertyValue> operator()(std::string NodeValues::*ptr) const
        {
            return content.*ptr;
        }

        std::optional<PropertyValue> operator()(double NodeValues::*ptr) const
        {
            return content.*ptr;
        }

        std::optional<PropertyValue> operator()(bool NodeValues::*ptr) const
        {
            return content.*ptr;
        }

        std::optional<PropertyValue> operator()(contracts::ResourceId NodeValues::*ptr) const
        {
            return content.*ptr;
        }

        std::optional<PropertyValue> operator()(ScrollPart NodeValues::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::ScrollPart, content.*ptr, true);
        }

        std::optional<PropertyValue> operator()(SliderPart NodeValues::*ptr) const
        {
            return FormatDomainEnum(EnumDomain::SliderPart, content.*ptr, true);
        }

        std::optional<PropertyValue> operator()(double NumberDomain::*ptr) const
        {
            return content.number_domain.*ptr;
        }
    };

    struct SnapshotWriter {
        SnapshotNode &snapshot;
        const PropBinding &binding;
        const PropertyValue &value;

        void operator()(double Style::*ptr) const
        {
            snapshot.style.*ptr = std::get<double>(value);
        }

        void operator()(std::optional<double> Style::*ptr) const
        {
            snapshot.style.*ptr = std::get<double>(value);
        }

        void operator()(bool Style::*ptr) const
        {
            snapshot.style.*ptr = std::get<bool>(value);
        }

        void operator()(contracts::Color Style::*ptr) const
        {
            snapshot.style.*ptr = std::get<contracts::Color>(value);
            if (binding.gradient) {
                (snapshot.style.*(binding.gradient)).reset();
            }
        }

        void operator()(std::optional<contracts::Color> Style::*ptr) const
        {
            snapshot.style.*ptr = std::get<contracts::Color>(value);
        }

        void operator()(double VisualPresentation::*ptr) const
        {
            snapshot.presentation.*ptr = std::get<double>(value);
        }

        void operator()(double NodeValues::*ptr) const
        {
            if (ptr == &NodeValues::value) {
                snapshot.value = std::get<double>(value);
            }
        }

        template <typename Other> void operator()(Other) const
        {
        }
    };
};

void Scene::PropertyBinder::ApplyToNode(Scene::Node &node, DslProperty id,
                                        const PropertyValue &value)
{
    static_assert(Impl::Validate(), "Runtime property bindings failed consteval validation");
    if (static_cast<std::size_t>(id) >= kPropCount) {
        return;
    }
    auto &content = node.EditContent();
    const auto &binding = Impl::BindingOf(id);
    const Impl::NodeWriter writer{node, content, binding, value};
    writer.RunPreWriteHook();
    std::visit(writer, binding.member);
}

std::optional<PropertyValue> Scene::PropertyBinder::ReadFromNode(const Scene::Node &node,
                                                                 DslProperty id)
{
    if (static_cast<std::size_t>(id) >= kPropCount) {
        return std::nullopt;
    }
    return std::visit(Impl::NodeReader{node.Content()}, Impl::BindingOf(id).member);
}

void Scene::PropertyBinder::ApplyToSnapshot(SnapshotNode &snapshot, DslProperty id,
                                            const PropertyValue &value)
{
    if (static_cast<std::size_t>(id) >= kPropCount) {
        return;
    }
    const auto &binding = Impl::BindingOf(id);
    std::visit(Impl::SnapshotWriter{snapshot, binding, value}, binding.member);
}

void Scene::PropertyBinder::AssignGradient(Style &style, DslProperty id,
                                           std::optional<contracts::Gradient> grad)
{
    if (static_cast<std::size_t>(id) >= kPropCount) {
        return;
    }
    if (const auto ptr = Impl::BindingOf(id).gradient) {
        style.*ptr = std::move(grad);
    }
}

} // namespace prism::runtime
