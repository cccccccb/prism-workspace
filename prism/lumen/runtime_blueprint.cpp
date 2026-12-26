#include "catalog_p.hpp"
#include "runtime_blueprint_p.hpp"

#include "prism/lumen/runtime.hpp"

#include "prism/runtime/blueprint.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace prism::lumen {

namespace detail {

std::optional<runtime::DslProperty> MapPropId(ir::PropId id) noexcept
{
    if (static_cast<std::size_t>(id) < ui::kPropCount &&
        ui::MetaOf(id).Has(ui::PropFlags::SceneBound)) {
        return id;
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

std::optional<contracts::GradientTemplate>
MaterializeGradientTemplate(const ir::CompiledPackageIR &ir, std::uint32_t gradient_id)
{
    if (gradient_id >= ir.gradients.size()) {
        return std::nullopt;
    }
    const auto &desc = ir.gradients[gradient_id];
    if (desc.kind > static_cast<std::uint8_t>(contracts::GradientKind::Sweep) ||
        desc.stops.offset > ir.gradient_stops.size() ||
        desc.stops.count > ir.gradient_stops.size() - desc.stops.offset) {
        return std::nullopt;
    }

    contracts::GradientTemplate out;
    out.kind = static_cast<contracts::GradientKind>(desc.kind);
    out.angle_deg = desc.angle_deg;
    out.uses_theme_token = desc.uses_theme_token;
    out.stops.reserve(desc.stops.count);
    for (std::uint32_t i = 0; i < desc.stops.count; ++i) {
        const auto &stop = ir.gradient_stops[desc.stops.offset + i];
        const auto color = UnpackColor(stop.rgba);
        out.stops.push_back({stop.offset, color.r, color.g, color.b, color.a,
                             std::string(ir.String(stop.theme_token))});
    }
    return out;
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

std::uint64_t HashKeyValue(const RuntimeValue &value) noexcept
{
    std::uint64_t h = 14695981039346656037ULL;
    auto mix_byte = [&h](std::uint8_t byte) noexcept {
        h ^= byte;
        h *= 1099511628211ULL;
    };
    if (const auto *s = std::get_if<std::string>(&value)) {
        mix_byte(1U);
        for (const unsigned char ch : *s) {
            mix_byte(ch);
        }
    } else if (const auto *n = std::get_if<double>(&value)) {
        mix_byte(2U);
        std::uint64_t bits = 0U;
        if (std::isnan(*n)) {
            bits = 0x7FF8000000000000ULL;
        } else {
            const double normalized = (*n == 0.0) ? 0.0 : *n;
            bits = std::bit_cast<std::uint64_t>(normalized);
        }
        for (int shift = 0; shift < 64; shift += 8) {
            mix_byte(static_cast<std::uint8_t>((bits >> shift) & 0xFFU));
        }
    } else if (const auto *b = std::get_if<bool>(&value)) {
        mix_byte(3U);
        mix_byte(*b ? 1U : 0U);
    } else {
        mix_byte(0U);
    }
    return h == 0U ? 1ULL : h;
}

std::int64_t EvaluateRowKey(const ir::CompiledPackageIR &ir, const StateStore &state,
                            const ModelProjectionCache *models, const ir::KeyedListDesc &list_desc,
                            const StructRow &row, std::size_t fallback_index, std::size_t row_index,
                            std::size_t row_count,
                            std::span<const LoopEvalFrame> outer_frames) noexcept
{
    if (list_desc.key_expr != ir::kInvalidIndex && list_desc.key_expr < ir.exprs.size()) {
        try {
            std::vector<LoopEvalFrame> frames;
            frames.reserve(outer_frames.size() + 1U);
            frames.insert(frames.end(), outer_frames.begin(), outer_frames.end());
            frames.push_back({&row, row_index, row_count});
            const ExprEvalContext ctx{ir, state, &row, row_index, row_count, frames, models};
            const RuntimeValue evaluated = EvaluateExpr(ctx, list_desc.key_expr);
            if (const auto *num = std::get_if<double>(&evaluated)) {
                return static_cast<std::int64_t>(std::llround(*num));
            }
            if (const auto *str = std::get_if<std::string>(&evaluated)) {
                std::uint64_t h = 14695981039346656037ULL;
                for (const unsigned char ch : *str) {
                    h ^= ch;
                    h *= 1099511628211ULL;
                }
                return static_cast<std::int64_t>(h);
            }
        } catch (...) {
        }
    }
    return row.key != 0 ? row.key : static_cast<std::int64_t>(fallback_index);
}

} // namespace detail

namespace {

using detail::MakeNodeSourceKey;
using detail::MapPropId;
using detail::NormalizePropString;
using detail::UnpackColor;

constexpr std::array<std::pair<ir::StateTrigger, runtime::StateCondition>, 7> kTriggerMap = {{
    {ir::StateTrigger::Hovered, runtime::StateCondition::Hovered},
    {ir::StateTrigger::Pressed, runtime::StateCondition::Pressed},
    {ir::StateTrigger::Focused, runtime::StateCondition::Focused},
    {ir::StateTrigger::FocusVisible, runtime::StateCondition::FocusVisible},
    {ir::StateTrigger::Dragging, runtime::StateCondition::Dragging},
    {ir::StateTrigger::Selected, runtime::StateCondition::Selected},
    {ir::StateTrigger::Disabled, runtime::StateCondition::Disabled},
}};

static bool SupportsBlueprintTransition(runtime::Kind kind, runtime::DslProperty prop) noexcept
{
    return ui::KindAllowsTransition(kind, prop);
}

static bool SupportsBlueprintState(runtime::Kind kind, runtime::DslProperty prop) noexcept
{
    return ui::KindAllowsStateOverride(kind, prop);
}

constexpr std::optional<runtime::EventSlot> MapEventSlot(ir::PropId prop) noexcept
{
    switch (prop) {
    case ir::PropId::Action:
        return runtime::EventSlot::Click;
    case ir::PropId::OnEdit:
        return runtime::EventSlot::Edit;
    case ir::PropId::OnChange:
        return runtime::EventSlot::Change;
    case ir::PropId::OnCommit:
        return runtime::EventSlot::Commit;
    case ir::PropId::OnHover:
        return runtime::EventSlot::HoverEnter;
    case ir::PropId::OnHoverLeave:
        return runtime::EventSlot::HoverLeave;
    default:
        return std::nullopt;
    }
}

static void ErasePropEntries(runtime::Blueprint &bp, runtime::DslProperty prop)
{
    for (auto it = bp.properties.begin(); it != bp.properties.end();) {
        it = it->id == prop ? bp.properties.erase(it) : std::next(it);
    }
    for (auto it = bp.theme_refs.begin(); it != bp.theme_refs.end();) {
        it = it->target == prop ? bp.theme_refs.erase(it) : std::next(it);
    }
    for (auto it = bp.gradient_templates.begin(); it != bp.gradient_templates.end();) {
        it = it->target == prop ? bp.gradient_templates.erase(it) : std::next(it);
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

static void SetBlueprintGradientTemplate(runtime::Blueprint &bp, runtime::DslProperty prop,
                                         contracts::GradientTemplate tmpl)
{
    ErasePropEntries(bp, prop);
    bp.gradient_templates.push_back({std::move(tmpl), prop});
}

class RuntimeValuePropApplier {
public:
    RuntimeValuePropApplier(const ir::CompiledPackageIR &ir, runtime::Blueprint &bp,
                            ir::PropId ir_prop, runtime::DslProperty prop) noexcept
        : ir_(ir), bp_(bp), ir_prop_(ir_prop), prop_(prop)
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

    void operator()(GradientId g) const
    {
        if (auto tmpl = detail::MaterializeGradientTemplate(ir_, g.index)) {
            SetBlueprintGradientTemplate(bp_, prop_, std::move(*tmpl));
        }
    }

    void operator()(const NestedListValue &) const noexcept
    {
    }

    void operator()(const std::string &s) const
    {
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
    const ir::CompiledPackageIR &ir_;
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

static bool HasArrowNotch(const runtime::Blueprint &bp) noexcept
{
    for (const auto &prop : bp.properties) {
        if (prop.id == runtime::DslProperty::Arrow) {
            const auto *val = std::get_if<std::string>(&prop.value);
            return val && *val == "notch";
        }
    }
    return false;
}

static void MergeLifecyclePose(runtime::LifecyclePose &dst, const runtime::LifecyclePose &src)
{
    if (!src.motion.empty()) {
        dst.motion = src.motion;
    }
    for (const auto &assign : src.properties) {
        bool replaced = false;
        for (auto &existing : dst.properties) {
            if (existing.id == assign.id) {
                existing.value = assign.value;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            dst.properties.push_back(assign);
        }
    }
}

class BlueprintMaterializer {
public:
    BlueprintMaterializer(const ir::CompiledPackageIR &ir, const StateStore &state,
                          const ModelProjectionCache *models)
        : ir_(ir), state_(state), models_(models)
    {
    }

    runtime::Blueprint Materialize(std::uint32_t node_id, const StructRow *item_row)
    {
        const auto &node = ir_.nodes.at(node_id);
        runtime::Blueprint bp;
        bp.kind = ui::IsScenePrimitive(node.kind) ? node.kind : runtime::Kind::Card;
        bp.source_key = detail::MakeNestedNodeSourceKey(node_id, row_path_, item_list_slot_);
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

        const ExprEvalContext ctx{ir_,          state_, item_row, item_row_index_, item_row_count_,
                                  loop_frames_, models_};
        if (node.key_expr != ir::kInvalidIndex) {
            bp.remount_key = detail::HashKeyValue(EvaluateExpr(ctx, node.key_expr));
        }
        if (node.shared_key_expr != ir::kInvalidIndex) {
            bp.shared_key = detail::HashKeyValue(EvaluateExpr(ctx, node.shared_key_expr));
        }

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
        if (node.layout_motion.length > 0U) {
            bp.layout_motion = std::string(ir_.String(node.layout_motion));
        }

        if (bp.kind == runtime::Kind::Visual) {
            if (!node.enter_pose.Empty()) {
                MergeLifecyclePose(bp.enter_pose,
                                   ConvertLifecyclePose(node.enter_pose, ir_.static_props));
            }
            if (!node.exit_pose.Empty()) {
                MergeLifecyclePose(bp.exit_pose,
                                   ConvertLifecyclePose(node.exit_pose, ir_.static_props));
            }
        }

        if (node.behaviors.count > 0U) {
            detail::MaterializeNodeBehaviors(ir_, node, bp, has_item_context_, item_list_index_,
                                             item_list_slot_, item_row_key_);
        }

        if (ui::IsPopupKind(node.kind) && HasArrowNotch(bp)) {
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
        if (preset.layout_motion.length > 0U) {
            bp.layout_motion = std::string(ir_.String(preset.layout_motion));
        }

        if (bp.kind == runtime::Kind::Visual) {
            if (!preset.enter_pose.Empty()) {
                bp.enter_pose = ConvertLifecyclePose(preset.enter_pose, ir_.preset_props);
            }
            if (!preset.exit_pose.Empty()) {
                bp.exit_pose = ConvertLifecyclePose(preset.exit_pose, ir_.preset_props);
            }
        }
    }

    runtime::LifecyclePose ConvertLifecyclePose(const ir::LifecyclePoseDesc &desc,
                                                const std::vector<ir::PropAssign> &pool) const
    {
        runtime::LifecyclePose pose;
        if (desc.motion_name.length > 0U) {
            pose.motion = std::string(ir_.String(desc.motion_name));
        }
        pose.properties.reserve(desc.props.count);
        for (std::uint32_t i = 0; i < desc.props.count; ++i) {
            const auto &assign = pool[desc.props.offset + i];
            const auto mapped = MapPropId(assign.prop);
            if (!mapped || assign.value.kind != ir::ValueKind::Number) {
                continue;
            }
            pose.properties.push_back({*mapped, assign.value.number_value});
        }
        return pose;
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

        if (const auto slot = MapEventSlot(assign.prop)) {
            if (assign.value.kind == ir::ValueKind::ActionCall &&
                assign.value.u32_a < ir_.action_calls.size()) {
                const auto &call = ir_.action_calls[assign.value.u32_a];
                const std::string action_name =
                    call.action_id < ir_.actions.size()
                        ? std::string(ir_.String(ir_.actions[call.action_id].name))
                        : std::string{};
                std::vector<runtime::EventRowRef> parents;
                if (row_path_.size() > 1U) {
                    parents.reserve(row_path_.size() - 1U);
                    for (std::size_t pi = 0; pi + 1U < row_path_.size(); ++pi) {
                        parents.push_back({row_path_[pi].list_index, row_path_[pi].row_key});
                    }
                }
                bp.events.Get(*slot) = runtime::EventBinding::LumenAction(
                    action_name, assign.value.u32_a, has_item_context_, item_list_index_,
                    item_list_slot_, item_row_key_, std::move(parents));
                return;
            }
            if (assign.value.kind == ir::ValueKind::LocalMutation) {
                bp.events.Get(*slot) = runtime::EventBinding::LumenMutation(assign.value.u32_a);
                return;
            }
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
            SetBlueprintProp(bp, *mapped, std::string(ir_.String({val.u32_a, val.u32_b})));
        } else if (val.kind == ir::ValueKind::Color) {
            SetBlueprintProp(bp, *mapped, UnpackColor(val.u32_a));
        } else if (val.kind == ir::ValueKind::Gradient) {
            if (auto tmpl = detail::MaterializeGradientTemplate(ir_, val.u32_a)) {
                SetBlueprintGradientTemplate(bp, *mapped, std::move(*tmpl));
            }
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
        }
    }

    void ApplyRuntimeValue(runtime::Blueprint &bp, ir::PropId ir_prop, runtime::DslProperty prop,
                           const RuntimeValue &val) const
    {
        std::visit(RuntimeValuePropApplier(ir_, bp, ir_prop, prop), val);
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
                    AppendChildNode(bp, region.root_node, nullptr);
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
            const ExprEvalContext ctx{
                ir_, state_, item_row, item_row_index_, item_row_count_, loop_frames_, models_};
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
            const ListValue *resolved =
                detail::ResolveListRows(ir_, state_, models_, list_desc, loop_frames_);
            const auto &rows = resolved->rows;
            const std::size_t limit = std::min<std::size_t>(rows.size(), list_desc.max_items);
            std::vector<std::size_t> visible_indices;
            visible_indices.reserve(limit);
            for (std::size_t i = 0; i < limit; ++i) {
                const StructRow &row = rows[i];
                if (list_desc.filter_expr != ir::kInvalidIndex) {
                    loop_frames_.push_back({&row, i, limit});
                    const ExprEvalContext ctx{ir_, state_, &row, i, limit, loop_frames_, models_};
                    const bool keep = EvaluateBoolExpr(ctx, list_desc.filter_expr);
                    loop_frames_.pop_back();
                    if (!keep) {
                        continue;
                    }
                }
                visible_indices.push_back(i);
            }

            const std::size_t vis_count = visible_indices.size();
            for (std::size_t vi = 0; vi < vis_count; ++vi) {
                const std::size_t raw_idx = visible_indices[vi];
                const StructRow &row = rows[raw_idx];
                if (list_desc.template_root != ir::kInvalidIndex) {
                    const bool prev_has = has_item_context_;
                    const std::uint32_t prev_list_idx = item_list_index_;
                    const std::uint32_t prev_slot = item_list_slot_;
                    const std::int64_t prev_key = item_row_key_;
                    const std::size_t prev_row_idx = item_row_index_;
                    const std::size_t prev_row_cnt = item_row_count_;
                    const std::int64_t row_key = detail::EvaluateRowKey(
                        ir_, state_, models_, list_desc, row, raw_idx, vi, vis_count, loop_frames_);
                    has_item_context_ = true;
                    item_list_index_ = child.control_flow_index;
                    item_list_slot_ = list_desc.source_slot;
                    item_row_index_ = vi;
                    item_row_count_ = vis_count;
                    item_row_key_ = row_key;
                    loop_frames_.push_back({&row, vi, vis_count});
                    row_path_.push_back({child.control_flow_index, row_key});
                    for (std::uint32_t tmpl_child = list_desc.template_root;
                         tmpl_child != ir::kInvalidIndex;
                         tmpl_child = ir_.nodes[tmpl_child].next_sibling) {
                        AppendChildNode(parent_bp, tmpl_child, &row);
                    }
                    row_path_.pop_back();
                    loop_frames_.pop_back();
                    has_item_context_ = prev_has;
                    item_list_index_ = prev_list_idx;
                    item_list_slot_ = prev_slot;
                    item_row_key_ = prev_key;
                    item_row_index_ = prev_row_idx;
                    item_row_count_ = prev_row_cnt;
                }
            }
            return;
        }

        parent_bp.children.push_back(Materialize(child_id, item_row));
    }

    const ir::CompiledPackageIR &ir_;
    const StateStore &state_;
    const ModelProjectionCache *models_{nullptr};
    std::vector<LoopEvalFrame> loop_frames_;
    std::vector<LoopRowLocator> row_path_;
    bool has_item_context_{false};
    std::uint32_t item_list_index_{0};
    std::uint32_t item_list_slot_{0};
    std::int64_t item_row_key_{0};
    std::size_t item_row_index_{0};
    std::size_t item_row_count_{0};
};

} // namespace

runtime::Blueprint LumenSession::BuildBlueprint() const
{
    if (!ir_ || ir_->root_node == ir::kInvalidIndex) {
        return {};
    }

    BlueprintMaterializer materializer(*ir_, state_, &model_cache_);
    return materializer.Materialize(ir_->root_node, nullptr);
}

} // namespace prism::lumen
