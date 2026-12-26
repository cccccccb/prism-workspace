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

template <typename EnumT> struct EnumBindingTraits;

template <> struct EnumBindingTraits<ui::Align> {
    static constexpr EnumDomain domain = EnumDomain::Align;
    static constexpr ui::Align fallback = ui::Align::Stretch;
};

template <> struct EnumBindingTraits<ui::Justify> {
    static constexpr EnumDomain domain = EnumDomain::Justify;
    static constexpr ui::Justify fallback = ui::Justify::Start;
};

template <> struct EnumBindingTraits<ui::Anchor> {
    static constexpr EnumDomain domain = EnumDomain::Anchor;
    static constexpr ui::Anchor fallback = ui::Anchor::Fill;
};

template <> struct EnumBindingTraits<OverflowMode> {
    static constexpr EnumDomain domain = EnumDomain::Overflow;
    static constexpr OverflowMode fallback = OverflowMode::Visible;
};

template <> struct EnumBindingTraits<InputShapeMode> {
    static constexpr EnumDomain domain = EnumDomain::InputShape;
    static constexpr InputShapeMode fallback = InputShapeMode::Visible;
};

template <> struct EnumBindingTraits<contracts::ImageFit> {
    static constexpr EnumDomain domain = EnumDomain::ImageFit;
    static constexpr contracts::ImageFit fallback = contracts::ImageFit::Fill;
};

template <> struct EnumBindingTraits<contracts::FontWeight> {
    static constexpr EnumDomain domain = EnumDomain::FontWeight;
    static constexpr contracts::FontWeight fallback = contracts::FontWeight::Regular;
};

template <> struct EnumBindingTraits<contracts::FontSlant> {
    static constexpr EnumDomain domain = EnumDomain::FontStyle;
    static constexpr contracts::FontSlant fallback = contracts::FontSlant::Normal;
};

template <> struct EnumBindingTraits<contracts::TextAlign> {
    static constexpr EnumDomain domain = EnumDomain::TextAlign;
    static constexpr contracts::TextAlign fallback = contracts::TextAlign::Start;
};

template <> struct EnumBindingTraits<contracts::TextWrap> {
    static constexpr EnumDomain domain = EnumDomain::TextWrap;
    static constexpr contracts::TextWrap fallback = contracts::TextWrap::None;
};

template <> struct EnumBindingTraits<contracts::TextMotion> {
    static constexpr EnumDomain domain = EnumDomain::TextMotion;
    static constexpr contracts::TextMotion fallback = contracts::TextMotion::None;
};

template <> struct EnumBindingTraits<ui::PopupPlacement> {
    static constexpr EnumDomain domain = EnumDomain::PopupPlacement;
    static constexpr ui::PopupPlacement fallback = ui::PopupPlacement::Auto;
};

template <> struct EnumBindingTraits<ui::PopupAnchorAlign> {
    static constexpr EnumDomain domain = EnumDomain::PopupAnchorAlign;
    static constexpr ui::PopupAnchorAlign fallback = ui::PopupAnchorAlign::Start;
};

template <> struct EnumBindingTraits<ui::PopupArrow> {
    static constexpr EnumDomain domain = EnumDomain::PopupArrow;
    static constexpr ui::PopupArrow fallback = ui::PopupArrow::None;
};

template <> struct EnumBindingTraits<ui::DismissPolicy> {
    static constexpr EnumDomain domain = EnumDomain::DismissPolicy;
    static constexpr ui::DismissPolicy fallback = ui::DismissPolicy::LightDismiss;
};

template <> struct EnumBindingTraits<ui::OverlayBackdrop> {
    static constexpr EnumDomain domain = EnumDomain::OverlayBackdrop;
    static constexpr ui::OverlayBackdrop fallback = ui::OverlayBackdrop::None;
};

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

    struct ShadowSlotBinding {
        bool inset{false};
        Style::ShadowField field{Style::ShadowField::Blur};
    };

    enum class GradientSlot : std::uint8_t { None = 0, Background, Border, Shadow };

    using MemberPointer = std::variant<
        UnboundMember, ShadowSlotBinding, double Style::*, std::optional<double> Style::*,
        bool Style::*, std::string Style::*, contracts::Color Style::*,
        std::optional<contracts::Color> Style::*, ui::Align Style::*, ui::Justify Style::*,
        ui::Anchor Style::*, OverflowMode Style::*, InputShapeMode Style::*,
        contracts::ImageFit Style::*, contracts::FontWeight Style::*, contracts::FontSlant Style::*,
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
        GradientSlot gradient{GradientSlot::None};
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
            {PropId::Background, &Style::background, GradientSlot::Background},
            {PropId::Foreground, &Style::foreground},
            {PropId::BorderWidth, &Style::border_width},
            {PropId::BorderColor, &Style::border_color, GradientSlot::Border},
            {PropId::ShadowBlur, ShadowSlotBinding{false, Style::ShadowField::Blur}},
            {PropId::ShadowX, ShadowSlotBinding{false, Style::ShadowField::OffsetX}},
            {PropId::ShadowY, ShadowSlotBinding{false, Style::ShadowField::OffsetY}},
            {PropId::ShadowSpread, ShadowSlotBinding{false, Style::ShadowField::Spread}},
            {PropId::ShadowStyle, ShadowSlotBinding{false, Style::ShadowField::StyleMode}},
            {PropId::ShadowColor, ShadowSlotBinding{false, Style::ShadowField::Color},
             GradientSlot::Shadow},
            {PropId::InnerShadowBlur, ShadowSlotBinding{true, Style::ShadowField::Blur}},
            {PropId::InnerShadowY, ShadowSlotBinding{true, Style::ShadowField::OffsetY}},
            {PropId::InnerShadowColor, ShadowSlotBinding{true, Style::ShadowField::Color}},
            {PropId::BackdropBlur, &Style::backdrop_blur},
            {PropId::Material, &Style::material},
            {PropId::InputShape, &Style::input_shape},
            {PropId::Font, &Style::font_size},
            {PropId::LineHeight, &Style::line_height},
            {PropId::Text, &NodeValues::text, GradientSlot::None, WriteHook::SyncTextEditor},
            {PropId::Placeholder, &NodeValues::placeholder},
            {PropId::PlaceholderColor, &Style::placeholder_color},
            {PropId::Icon, &NodeValues::icon},
            {PropId::Source, &NodeValues::image, GradientSlot::None, WriteHook::ResetImage},
            {PropId::ImageFit, &Style::image_fit},
            {PropId::Value, &NodeValues::value, GradientSlot::None, WriteHook::BumpSliderRevision},
            {PropId::Checked, &NodeValues::checked, GradientSlot::None,
             WriteHook::BumpCheckedRevision},
            {PropId::Visible, &Style::visible},
            {PropId::Enabled, &NodeValues::enabled},
            {PropId::SelectedKey, &NodeValues::selected_key, GradientSlot::None,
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
            {PropId::SurfaceAnchor, &NodeValues::surface_anchor},
        }};
    }

    static consteval bool BindingTypeMatches(ValueType type, const MemberPointer &member)
    {
        if (std::holds_alternative<UnboundMember>(member)) {
            return true;
        }
        if (const auto *shadow = std::get_if<ShadowSlotBinding>(&member)) {
            switch (shadow->field) {
            case Style::ShadowField::Blur:
            case Style::ShadowField::OffsetX:
            case Style::ShadowField::OffsetY:
            case Style::ShadowField::Spread:
                return type == ValueType::Number;
            case Style::ShadowField::StyleMode:
                return type == ValueType::Enum;
            case Style::ShadowField::Color:
                return type == ValueType::Color;
            }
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
            if (meta.Has(PropFlags::GradientCapable) != (binding.gradient != GradientSlot::None)) {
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

        void operator()(ShadowSlotBinding slot) const
        {
            content.style.WriteShadowField(slot.inset, slot.field, value);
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
            if (binding.gradient == GradientSlot::Background) {
                content.style.background_gradient.reset();
            } else if (binding.gradient == GradientSlot::Border) {
                content.style.border_gradient.reset();
            }
        }

        void operator()(std::optional<contracts::Color> Style::*ptr) const
        {
            content.style.*ptr = std::get<contracts::Color>(value);
        }

        template <typename EnumT>
            requires std::is_enum_v<EnumT>
        void operator()(EnumT Style::*ptr) const
        {
            using Traits = EnumBindingTraits<EnumT>;
            content.style.*ptr =
                ParseDomainEnum(Traits::domain, std::get<std::string>(value), Traits::fallback);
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

        std::optional<PropertyValue> operator()(ShadowSlotBinding slot) const
        {
            return content.style.ReadShadowField(slot.inset, slot.field);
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

        template <typename EnumT>
            requires std::is_enum_v<EnumT>
        std::optional<PropertyValue> operator()(EnumT Style::*ptr) const
        {
            return FormatDomainEnum(EnumBindingTraits<EnumT>::domain, content.style.*ptr);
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

        void operator()(ShadowSlotBinding slot) const
        {
            snapshot.style.WriteShadowField(slot.inset, slot.field, value);
        }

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
            if (binding.gradient == GradientSlot::Background) {
                snapshot.style.background_gradient.reset();
            } else if (binding.gradient == GradientSlot::Border) {
                snapshot.style.border_gradient.reset();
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
    switch (Impl::BindingOf(id).gradient) {
    case Impl::GradientSlot::Background:
        style.background_gradient = std::move(grad);
        break;
    case Impl::GradientSlot::Border:
        style.border_gradient = std::move(grad);
        break;
    case Impl::GradientSlot::Shadow:
        if (grad) {
            style.EnsurePrimaryShadow(false).gradient = std::move(grad);
        } else if (auto *slot = style.FindPrimaryShadow(false)) {
            slot->gradient.reset();
        }
        break;
    case Impl::GradientSlot::None:
        break;
    }
}

} // namespace prism::runtime
