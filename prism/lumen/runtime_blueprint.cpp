#include "catalog_p.hpp"
#include "runtime_blueprint_p.hpp"

#include "prism/lumen/runtime.hpp"

#include "prism/runtime/blueprint.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace prism::lumen {

namespace {

constexpr std::array<std::pair<ir::ControlKind, runtime::Kind>, 28> kControlKindMap = {{
    {ir::ControlKind::Card, runtime::Kind::Box},
    {ir::ControlKind::VStack, runtime::Kind::Column},
    {ir::ControlKind::HStack, runtime::Kind::Row},
    {ir::ControlKind::Grid, runtime::Kind::Column},
    {ir::ControlKind::Text, runtime::Kind::Text},
    {ir::ControlKind::Image, runtime::Kind::Image},
    {ir::ControlKind::Icon, runtime::Kind::Icon},
    {ir::ControlKind::IconButton, runtime::Kind::IconButton},
    {ir::ControlKind::Progress, runtime::Kind::Progress},
    {ir::ControlKind::Toggle, runtime::Kind::Toggle},
    {ir::ControlKind::Checkbox, runtime::Kind::Checkbox},
    {ir::ControlKind::RadioGroup, runtime::Kind::RadioGroup},
    {ir::ControlKind::Radio, runtime::Kind::Radio},
    {ir::ControlKind::SegmentGroup, runtime::Kind::SegmentGroup},
    {ir::ControlKind::Segment, runtime::Kind::Segment},
    {ir::ControlKind::Slider, runtime::Kind::Slider},
    {ir::ControlKind::Separator, runtime::Kind::Separator},
    {ir::ControlKind::InteractionTarget, runtime::Kind::InteractionTarget},
    {ir::ControlKind::Visual, runtime::Kind::Visual},
    {ir::ControlKind::TextField, runtime::Kind::TextField},
    {ir::ControlKind::TextArea, runtime::Kind::TextArea},
    {ir::ControlKind::ScrollView, runtime::Kind::ScrollView},
    {ir::ControlKind::Popup, runtime::Kind::Popup},
    {ir::ControlKind::Menu, runtime::Kind::Menu},
    {ir::ControlKind::MenuItem, runtime::Kind::MenuItem},
    {ir::ControlKind::MenuBack, runtime::Kind::MenuBack},
    {ir::ControlKind::Tooltip, runtime::Kind::Tooltip},
    {ir::ControlKind::VideoSurface, runtime::Kind::Box},
}};

constexpr std::array<std::pair<ir::PropId, runtime::DslProperty>, 66> kPropMap = {{
    {ir::PropId::Width, runtime::DslProperty::Width},
    {ir::PropId::Height, runtime::DslProperty::Height},
    {ir::PropId::X, runtime::DslProperty::X},
    {ir::PropId::Y, runtime::DslProperty::Y},
    {ir::PropId::Flex, runtime::DslProperty::Flex},
    {ir::PropId::Spacing, runtime::DslProperty::Spacing},
    {ir::PropId::Padding, runtime::DslProperty::Padding},
    {ir::PropId::PaddingX, runtime::DslProperty::PaddingX},
    {ir::PropId::PaddingY, runtime::DslProperty::PaddingY},
    {ir::PropId::Inset, runtime::DslProperty::Inset},
    {ir::PropId::CornerRadius, runtime::DslProperty::Radius},
    {ir::PropId::Clip, runtime::DslProperty::Clip},
    {ir::PropId::Align, runtime::DslProperty::Align},
    {ir::PropId::Justify, runtime::DslProperty::Justify},
    {ir::PropId::Anchor, runtime::DslProperty::Anchor},
    {ir::PropId::Overflow, runtime::DslProperty::Overflow},
    {ir::PropId::Background, runtime::DslProperty::Background},
    {ir::PropId::Foreground, runtime::DslProperty::Foreground},
    {ir::PropId::BorderWidth, runtime::DslProperty::BorderWidth},
    {ir::PropId::BorderColor, runtime::DslProperty::BorderColor},
    {ir::PropId::ShadowBlur, runtime::DslProperty::ShadowBlur},
    {ir::PropId::ShadowX, runtime::DslProperty::ShadowX},
    {ir::PropId::ShadowY, runtime::DslProperty::ShadowY},
    {ir::PropId::ShadowSpread, runtime::DslProperty::ShadowSpread},
    {ir::PropId::ShadowStyle, runtime::DslProperty::ShadowStyle},
    {ir::PropId::ShadowColor, runtime::DslProperty::ShadowColor},
    {ir::PropId::InnerShadowBlur, runtime::DslProperty::InnerShadowBlur},
    {ir::PropId::InnerShadowY, runtime::DslProperty::InnerShadowY},
    {ir::PropId::InnerShadowColor, runtime::DslProperty::InnerShadowColor},
    {ir::PropId::BackdropBlur, runtime::DslProperty::BackdropBlur},
    {ir::PropId::Material, runtime::DslProperty::Material},
    {ir::PropId::InputShape, runtime::DslProperty::InputShape},
    {ir::PropId::Font, runtime::DslProperty::Font},
    {ir::PropId::LineHeight, runtime::DslProperty::LineHeight},
    {ir::PropId::Text, runtime::DslProperty::Text},
    {ir::PropId::Placeholder, runtime::DslProperty::Placeholder},
    {ir::PropId::PlaceholderColor, runtime::DslProperty::PlaceholderColor},
    {ir::PropId::Icon, runtime::DslProperty::Icon},
    {ir::PropId::Source, runtime::DslProperty::Source},
    {ir::PropId::ImageFit, runtime::DslProperty::ImageFit},
    {ir::PropId::Value, runtime::DslProperty::Value},
    {ir::PropId::Checked, runtime::DslProperty::Checked},
    {ir::PropId::Visible, runtime::DslProperty::Visible},
    {ir::PropId::Enabled, runtime::DslProperty::Enabled},
    {ir::PropId::SelectedKey, runtime::DslProperty::SelectedKey},
    {ir::PropId::OptionKey, runtime::DslProperty::OptionKey},
    {ir::PropId::Minimum, runtime::DslProperty::Minimum},
    {ir::PropId::Maximum, runtime::DslProperty::Maximum},
    {ir::PropId::Step, runtime::DslProperty::Step},
    {ir::PropId::SliderPart, runtime::DslProperty::SliderPart},
    {ir::PropId::ScrollSpeed, runtime::DslProperty::ScrollSpeed},
    {ir::PropId::ScrollPart, runtime::DslProperty::ScrollPart},
    {ir::PropId::Opacity, runtime::DslProperty::Opacity},
    {ir::PropId::TranslateX, runtime::DslProperty::TranslateX},
    {ir::PropId::TranslateY, runtime::DslProperty::TranslateY},
    {ir::PropId::ScaleX, runtime::DslProperty::ScaleX},
    {ir::PropId::ScaleY, runtime::DslProperty::ScaleY},
    {ir::PropId::OriginX, runtime::DslProperty::OriginX},
    {ir::PropId::OriginY, runtime::DslProperty::OriginY},
    {ir::PropId::Action, runtime::DslProperty::Action},
    {ir::PropId::OnEdit, runtime::DslProperty::Action},
    {ir::PropId::OnChange, runtime::DslProperty::Action},
    {ir::PropId::OnCommit, runtime::DslProperty::Action},
    {ir::PropId::OnHover, runtime::DslProperty::HoverAction},
    {ir::PropId::PopupFor, runtime::DslProperty::PopupFor},
    {ir::PropId::TooltipDelayMs, runtime::DslProperty::TooltipDelayMs},
}};

constexpr std::array<std::pair<ir::StateTrigger, runtime::StateCondition>, 7> kTriggerMap = {{
    {ir::StateTrigger::Hovered, runtime::StateCondition::Hovered},
    {ir::StateTrigger::Pressed, runtime::StateCondition::Pressed},
    {ir::StateTrigger::Focused, runtime::StateCondition::Focused},
    {ir::StateTrigger::FocusVisible, runtime::StateCondition::FocusVisible},
    {ir::StateTrigger::Dragging, runtime::StateCondition::Dragging},
    {ir::StateTrigger::Selected, runtime::StateCondition::Selected},
    {ir::StateTrigger::Disabled, runtime::StateCondition::Disabled},
}};

static runtime::Kind MapControlKind(ir::ControlKind kind) noexcept
{
    for (const auto &[src, dst] : kControlKindMap) {
        if (src == kind) {
            return dst;
        }
    }
    return runtime::Kind::Box;
}

} // namespace

namespace detail {

std::optional<runtime::DslProperty> MapPropId(ir::PropId id) noexcept
{
    for (const auto &[src, dst] : kPropMap) {
        if (src == id) {
            return dst;
        }
    }
    return std::nullopt;
}

contracts::Color UnpackColor(std::uint32_t rgba) noexcept
{
    return {static_cast<std::uint8_t>((rgba >> 24U) & 0xFFU),
            static_cast<std::uint8_t>((rgba >> 16U) & 0xFFU),
            static_cast<std::uint8_t>((rgba >> 8U) & 0xFFU),
            static_cast<std::uint8_t>(rgba & 0xFFU)};
}

std::string NormalizePropString(runtime::DslProperty prop, std::string value)
{
    if (prop == runtime::DslProperty::Icon && !value.starts_with("asset:")) {
        for (char &ch : value) {
            if (ch == '_') {
                ch = '-';
            }
        }
    }
    return value;
}

std::uint64_t MakeNodeSourceKey(std::uint32_t template_node, bool has_row, std::uint32_t list_slot,
                                std::int64_t row_key) noexcept
{
    if (!has_row) {
        return (static_cast<std::uint64_t>(template_node) + 1ULL) << 32U;
    }
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&h](std::uint64_t v) noexcept {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(static_cast<std::uint64_t>(template_node) + 1ULL);
    mix(static_cast<std::uint64_t>(list_slot) + 0x9E3779B9ULL);
    mix(static_cast<std::uint64_t>(row_key));
    return h == 0ULL ? 1ULL : h;
}

} // namespace detail

namespace {

using detail::MakeNodeSourceKey;
using detail::MapPropId;
using detail::NormalizePropString;
using detail::UnpackColor;

static bool SupportsBlueprintTransition(runtime::Kind kind, runtime::DslProperty prop) noexcept
{
    switch (prop) {
    case runtime::DslProperty::Background:
    case runtime::DslProperty::TranslateX:
    case runtime::DslProperty::TranslateY:
    case runtime::DslProperty::ScaleX:
    case runtime::DslProperty::ScaleY:
    case runtime::DslProperty::Opacity:
        return kind == runtime::Kind::Visual;
    case runtime::DslProperty::Foreground:
        return kind == runtime::Kind::Text || kind == runtime::Kind::Icon ||
               kind == runtime::Kind::IconButton || kind == runtime::Kind::Progress ||
               kind == runtime::Kind::Toggle;
    case runtime::DslProperty::Value:
        return kind == runtime::Kind::Progress;
    default:
        return false;
    }
}

static bool SupportsBlueprintState(runtime::Kind kind, runtime::DslProperty prop) noexcept
{
    return prop != runtime::DslProperty::Value && SupportsBlueprintTransition(kind, prop);
}

static void ErasePropEntries(runtime::Blueprint &bp, runtime::DslProperty prop)
{
    for (auto it = bp.properties.begin(); it != bp.properties.end();) {
        it = it->id == prop ? bp.properties.erase(it) : std::next(it);
    }
    for (auto it = bp.theme_refs.begin(); it != bp.theme_refs.end();) {
        it = it->target == prop ? bp.theme_refs.erase(it) : std::next(it);
    }
    for (auto it = bp.gradient_specs.begin(); it != bp.gradient_specs.end();) {
        it = it->target == prop ? bp.gradient_specs.erase(it) : std::next(it);
    }
}

static void SetBlueprintProp(runtime::Blueprint &bp, runtime::DslProperty prop,
                             runtime::PropertyValue value)
{
    if (auto *str = std::get_if<std::string>(&value)) {
        *str = NormalizePropString(prop, std::move(*str));
    }

    ErasePropEntries(bp, prop);
    bp.properties.push_back({prop, std::move(value)});
}

static void SetBlueprintThemeRef(runtime::Blueprint &bp, runtime::DslProperty prop,
                                 std::string token)
{
    ErasePropEntries(bp, prop);
    bp.theme_refs.push_back({std::move(token), prop});
}

static void SetBlueprintGradientSpec(runtime::Blueprint &bp, runtime::DslProperty prop,
                                     std::string spec)
{
    ErasePropEntries(bp, prop);
    bp.gradient_specs.push_back({std::move(spec), prop});
}

class RuntimeValuePropApplier {
public:
    RuntimeValuePropApplier(runtime::Blueprint &bp, ir::PropId ir_prop,
                            runtime::DslProperty prop) noexcept
        : bp_(bp), ir_prop_(ir_prop), prop_(prop)
    {
    }

    void operator()(std::monostate) const noexcept
    {
    }

    void operator()(double n) const
    {
        SetBlueprintProp(bp_, prop_, n);
    }

    void operator()(bool b) const
    {
        SetBlueprintProp(bp_, prop_, b);
    }

    void operator()(const std::string &s) const
    {
        constexpr std::string_view kGradientPrefix = PRISM_LUMEN_GRADIENT_PREFIX;
        if (s.starts_with(kGradientPrefix)) {
            SetBlueprintGradientSpec(bp_, prop_, s.substr(kGradientPrefix.size()));
            return;
        }

        constexpr std::string_view kThemePrefix = PRISM_LUMEN_THEME_TOKEN_PREFIX;
        if (s.starts_with(kThemePrefix)) {
            SetBlueprintThemeRef(bp_, prop_, s.substr(kThemePrefix.size()));
            return;
        }

        SetBlueprintProp(bp_, prop_, s);
    }

    void operator()(std::uint32_t value) const
    {
        if (const auto *desc = DescribeProp(ir_prop_); desc &&
                                                       desc->enum_domain != EnumDomain::None &&
                                                       desc->enum_domain != EnumDomain::Icon) {
            if (const auto name = ResolveEnumName(desc->enum_domain, value)) {
                SetBlueprintProp(bp_, prop_, std::string(*name));
            }
            return;
        }

        SetBlueprintProp(bp_, prop_, UnpackColor(value));
    }

private:
    runtime::Blueprint &bp_;
    ir::PropId ir_prop_;
    runtime::DslProperty prop_;
};

static runtime::AttachedPanelRecipe CanonicalOptionCPanelRecipe()
{
    return {runtime::ContourThemeNumber{"panel_radius"},
            runtime::ContourThemeNumber{"panel_neck_width"},
            runtime::ContourThemeNumber{"panel_neck_height"},
            runtime::ContourFallback::Detached,
            contracts::PanelNeckShape::RoundedTriangle,
            {0.0, 256.0, true},
            {0.0, 256.0, true},
            {0.0, 48.0, true}};
}

static bool HasMaterialProperty(const runtime::Blueprint &bp, std::string_view expected) noexcept
{
    for (const auto &prop : bp.properties) {
        if (prop.id == runtime::DslProperty::Material) {
            const auto *val = std::get_if<std::string>(&prop.value);
            return val && *val == expected;
        }
    }
    return false;
}

class BlueprintMaterializer {
public:
    BlueprintMaterializer(const ir::CompiledPackageIR &ir, const StateStore &state)
        : ir_(ir), state_(state)
    {
    }

    runtime::Blueprint Materialize(std::uint32_t node_id, const StructRow *item_row)
    {
        const auto &node = ir_.nodes.at(node_id);
        runtime::Blueprint bp;
        bp.kind = MapControlKind(node.kind);
        bp.source_key =
            MakeNodeSourceKey(node_id, has_item_context_, item_list_slot_, item_row_key_);
        bp.presentation_scope_override = node.needs_presentation_scope;

        if (node.chunk_id < ir_.chunks.size()) {
            const auto &chunk = ir_.chunks[node.chunk_id];
            if (chunk.root_node == node_id && chunk.cache_hint != ir::CacheEligibility::None) {
                bp.cache_boundary = true;
            }
        }

        if (node.preset_id < ir_.presets.size()) {
            ApplyPreset(bp, ir_.presets[node.preset_id]);
        }

        for (std::uint32_t i = 0; i < node.static_props.count; ++i) {
            ApplyStaticProp(bp, ir_.static_props[node.static_props.offset + i]);
        }

        const ExprEvalContext ctx{ir_, state_, item_row};
        for (std::uint32_t i = 0; i < node.dynamic_bindings.count; ++i) {
            const auto &dyn = ir_.dyn_bindings[node.dynamic_bindings.offset + i];
            const auto mapped = MapPropId(dyn.prop);
            if (!mapped) {
                continue;
            }
            const RuntimeValue value = EvaluateExpr(ctx, dyn.expr_index);
            ApplyRuntimeValue(bp, dyn.prop, *mapped, value);
        }

        for (std::uint32_t i = 0; i < node.transitions.count; ++i) {
            const auto &tr = ir_.transitions[node.transitions.offset + i];
            if (const auto mapped = MapPropId(tr.prop)) {
                AddTransition(bp, *mapped, std::string(ir_.String(tr.motion_name)));
            }
        }

        if (node.kind == ir::ControlKind::Popup && HasMaterialProperty(bp, "panel")) {
            bp.contour_recipe = CanonicalOptionCPanelRecipe();
        }

        if (node.kind == ir::ControlKind::Slot) {
            MountRegionSlot(bp, node);
            return bp;
        }

        for (std::uint32_t child = node.first_child; child != ir::kInvalidIndex;
             child = ir_.nodes[child].next_sibling) {
            AppendChildNode(bp, child, item_row);
        }

        return bp;
    }

private:
    void ApplyPreset(runtime::Blueprint &bp, const ir::PresetDesc &preset)
    {
        for (std::uint32_t i = 0; i < preset.base_props.count; ++i) {
            ApplyStaticProp(bp, ir_.preset_props[preset.base_props.offset + i]);
        }

        for (std::uint32_t i = 0; i < preset.state_overrides.count; ++i) {
            const auto &ov = ir_.state_overrides[preset.state_overrides.offset + i];
            runtime::StateRule rule;
            for (const auto &[src, dst] : kTriggerMap) {
                if (src == ov.trigger) {
                    rule.condition = dst;
                    break;
                }
            }
            for (std::uint32_t p = 0; p < ov.props.count; ++p) {
                const auto &assign = ir_.preset_props[ov.props.offset + p];
                const auto mapped = MapPropId(assign.prop);
                if (!mapped || !SupportsBlueprintState(bp.kind, *mapped)) {
                    continue;
                }

                if (assign.value.kind == ir::ValueKind::ThemeToken) {
                    rule.theme_refs.push_back(
                        {std::string(ir_.String({assign.value.u32_a, assign.value.u32_b})),
                         *mapped});
                } else if (assign.value.kind == ir::ValueKind::Number) {
                    rule.properties.push_back({*mapped, assign.value.number_value});
                } else if (assign.value.kind == ir::ValueKind::Color) {
                    rule.properties.push_back({*mapped, UnpackColor(assign.value.u32_a)});
                }
            }
            if (!rule.properties.empty() || !rule.theme_refs.empty()) {
                bp.state_rules.push_back(std::move(rule));
            }
        }

        for (std::uint32_t i = 0; i < preset.transitions.count; ++i) {
            const auto &tr = ir_.transitions[preset.transitions.offset + i];
            if (const auto mapped = MapPropId(tr.prop)) {
                AddTransition(bp, *mapped, std::string(ir_.String(tr.motion_name)));
            }
        }
    }

    static void AddTransition(runtime::Blueprint &bp, runtime::DslProperty prop, std::string motion)
    {
        if (!SupportsBlueprintTransition(bp.kind, prop)) {
            return;
        }

        for (auto &existing : bp.transitions) {
            if (existing.property == prop) {
                existing.duration_ms = 0;
                existing.easing = animation::Easing::Linear;
                existing.motion = std::move(motion);
                return;
            }
        }

        runtime::TransitionSpec spec{};
        spec.property = prop;
        spec.duration_ms = 0;
        spec.easing = animation::Easing::Linear;
        spec.motion = std::move(motion);
        bp.transitions.push_back(std::move(spec));
    }

    void ApplyStaticProp(runtime::Blueprint &bp, const ir::PropAssign &assign)
    {
        if (assign.prop == ir::PropId::GestureAction &&
            assign.value.kind == ir::ValueKind::String) {
            if (!bp.gesture) {
                bp.gesture = runtime::GestureSpec{};
            }
            bp.gesture->action = std::string(ir_.String({assign.value.u32_a, assign.value.u32_b}));
            return;
        }

        if (assign.prop == ir::PropId::GestureThreshold &&
            assign.value.kind == ir::ValueKind::Number) {
            if (!bp.gesture) {
                bp.gesture = runtime::GestureSpec{};
            }
            bp.gesture->threshold = assign.value.number_value;
            return;
        }

        const auto mapped = MapPropId(assign.prop);
        if (!mapped) {
            return;
        }

        const auto &val = assign.value;
        if (val.kind == ir::ValueKind::ThemeToken) {
            SetBlueprintThemeRef(bp, *mapped, std::string(ir_.String({val.u32_a, val.u32_b})));
        } else if (val.kind == ir::ValueKind::Number) {
            SetBlueprintProp(bp, *mapped, val.number_value);
        } else if (val.kind == ir::ValueKind::Bool) {
            SetBlueprintProp(bp, *mapped, val.u32_a != 0U);
        } else if (val.kind == ir::ValueKind::String) {
            std::string str(ir_.String({val.u32_a, val.u32_b}));
            if (assign.prop == ir::PropId::PopupFor) {
                str = ResolvePopupForString(std::move(str));
            }
            SetBlueprintProp(bp, *mapped, std::move(str));
        } else if (val.kind == ir::ValueKind::Color) {
            SetBlueprintProp(bp, *mapped, UnpackColor(val.u32_a));
        } else if (val.kind == ir::ValueKind::Gradient) {
            SetBlueprintGradientSpec(bp, *mapped, std::string(ir_.String({val.u32_a, val.u32_b})));
        } else if (val.kind == ir::ValueKind::Enum) {
            if (const auto *desc = DescribeProp(assign.prop);
                desc && desc->enum_domain != EnumDomain::None &&
                desc->enum_domain != EnumDomain::Icon) {
                if (const auto name = ResolveEnumName(desc->enum_domain, val.u32_a)) {
                    SetBlueprintProp(bp, *mapped, std::string(*name));
                }
            }
        } else if (val.kind == ir::ValueKind::AssetId && val.u32_a < ir_.assets.size()) {
            const auto &asset = ir_.assets[val.u32_a];
            const auto uri = asset.logical_path.length > 0
                                 ? ir_.String(asset.logical_path)
                                 : ir_.String(asset.resolved_relative_path);
            if (*mapped == runtime::DslProperty::Icon) {
                SetBlueprintProp(bp, *mapped, "asset:" + std::string(uri));
            } else {
                SetBlueprintProp(bp, *mapped, std::string(uri));
            }
        } else if (val.kind == ir::ValueKind::ActionCall) {
            std::string encoded =
                std::string(PRISM_LUMEN_ACTION_CALL_PREFIX) + std::to_string(val.u32_a);
            if (has_item_context_) {
                encoded.push_back('@');
                encoded += std::to_string(item_list_slot_);
                encoded.push_back(':');
                encoded += std::to_string(item_row_key_);
            }
            SetBlueprintProp(bp, *mapped, std::move(encoded));
        } else if (val.kind == ir::ValueKind::LocalMutation) {
            SetBlueprintProp(bp, *mapped,
                             std::string(PRISM_LUMEN_LOCAL_MUTATION_PREFIX) +
                                 std::to_string(val.u32_a));
        }
    }

    static void ApplyRuntimeValue(runtime::Blueprint &bp, ir::PropId ir_prop,
                                  runtime::DslProperty prop, const RuntimeValue &val)
    {
        std::visit(RuntimeValuePropApplier(bp, ir_prop, prop), val);
    }

    void MountRegionSlot(runtime::Blueprint &bp, const ir::TemplateNode &slot_node)
    {
        for (std::uint32_t i = 0; i < slot_node.static_props.count; ++i) {
            const auto &assign = ir_.static_props[slot_node.static_props.offset + i];
            if (assign.prop == ir::PropId::SlotTarget && assign.value.u32_a < ir_.regions.size()) {
                const auto &region = ir_.regions[assign.value.u32_a];
                bp.region = std::string(ir_.String(region.name));
                if (region.root_node != ir::kInvalidIndex) {
                    bp.region_mounted = true;
                    bp.children.push_back(Materialize(region.root_node, nullptr));
                }
            }
        }
    }

    void AppendChildNode(runtime::Blueprint &parent_bp, std::uint32_t child_id,
                         const StructRow *item_row)
    {
        const auto &child = ir_.nodes[child_id];
        if (child.kind == ir::ControlKind::Conditional &&
            child.control_flow_index < ir_.conditionals.size()) {
            const auto &cond = ir_.conditionals[child.control_flow_index];
            const ExprEvalContext ctx{ir_, state_, item_row};
            const bool taken = EvaluateBoolExpr(ctx, cond.condition_expr);
            const auto range = taken ? cond.then_children : cond.else_children;
            for (std::uint32_t n = range.offset; n < range.offset + range.count; ++n) {
                if (ir_.nodes[n].parent == child_id) {
                    AppendChildNode(parent_bp, n, item_row);
                }
            }
            return;
        }

        if (child.kind == ir::ControlKind::KeyedList &&
            child.control_flow_index < ir_.keyed_lists.size()) {
            const auto &list_desc = ir_.keyed_lists[child.control_flow_index];
            const auto &rows = state_.List(list_desc.source_slot).rows;
            const std::size_t limit = std::min<std::size_t>(rows.size(), list_desc.max_items);
            for (std::size_t i = 0; i < limit; ++i) {
                const StructRow &row = rows[i];
                if (list_desc.filter_expr != ir::kInvalidIndex) {
                    const ExprEvalContext ctx{ir_, state_, &row};
                    if (!EvaluateBoolExpr(ctx, list_desc.filter_expr)) {
                        continue;
                    }
                }

                if (list_desc.template_root != ir::kInvalidIndex) {
                    const bool prev_has = has_item_context_;
                    const std::uint32_t prev_slot = item_list_slot_;
                    const std::int64_t prev_key = item_row_key_;
                    has_item_context_ = true;
                    item_list_slot_ = list_desc.source_slot;
                    item_row_key_ = row.key;
                    parent_bp.children.push_back(Materialize(list_desc.template_root, &row));
                    has_item_context_ = prev_has;
                    item_list_slot_ = prev_slot;
                    item_row_key_ = prev_key;
                }
            }
            return;
        }

        parent_bp.children.push_back(Materialize(child_id, item_row));
    }

    std::string ResolvePopupForString(std::string value) const
    {
        for (std::uint32_t call_idx = 0; call_idx < ir_.action_calls.size(); ++call_idx) {
            const auto &call = ir_.action_calls[call_idx];
            if (call.action_id < ir_.actions.size() &&
                ir_.String(ir_.actions[call.action_id].name) == value) {
                return std::string(PRISM_LUMEN_ACTION_CALL_PREFIX) + std::to_string(call_idx);
            }
        }
        return value;
    }

    const ir::CompiledPackageIR &ir_;
    const StateStore &state_;
    bool has_item_context_{false};
    std::uint32_t item_list_slot_{0};
    std::int64_t item_row_key_{0};
};

} // namespace

runtime::Blueprint LumenSession::BuildBlueprint() const
{
    if (!ir_ || ir_->root_node == ir::kInvalidIndex) {
        return {};
    }

    BlueprintMaterializer materializer(*ir_, state_);
    return materializer.Materialize(ir_->root_node, nullptr);
}

} // namespace prism::lumen
