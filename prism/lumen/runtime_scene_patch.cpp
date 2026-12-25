#include "catalog_p.hpp"
#include "runtime_blueprint_p.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace prism::lumen {

namespace {

bool IsPatchableDslProperty(runtime::DslProperty prop) noexcept
{
    return ui::MetaOf(prop).Has(ui::PropFlags::Patchable);
}

std::optional<runtime::NodePatch> BuildScenePatch(const ir::CompiledPackageIR &ir,
                                                  std::uint64_t source_key, ir::PropId ir_prop,
                                                  runtime::DslProperty prop,
                                                  const RuntimeValue &val)
{
    runtime::NodePatch patch;
    patch.source_key = source_key;
    patch.property = prop;

    if (const auto *n = std::get_if<double>(&val)) {
        patch.value = runtime::PropertyValue{*n};
        return patch;
    }
    if (const auto *b = std::get_if<bool>(&val)) {
        patch.value = runtime::PropertyValue{*b};
        return patch;
    }
    if (const auto *g = std::get_if<GradientId>(&val)) {
        auto tmpl = detail::MaterializeGradientTemplate(ir, g->index);
        if (!tmpl) {
            return std::nullopt;
        }
        patch.value = runtime::GradientTemplateRef{std::move(*tmpl), prop};
        return patch;
    }
    if (const auto *s = std::get_if<std::string>(&val)) {
        constexpr std::string_view kTheme = PRISM_LUMEN_THEME_TOKEN_PREFIX;
        if (s->starts_with(kTheme)) {
            patch.value = runtime::ThemeRef{s->substr(kTheme.size()), prop};
            return patch;
        }
        patch.value = runtime::PropertyValue{detail::NormalizePropString(prop, *s)};
        return patch;
    }
    if (const auto *u = std::get_if<std::uint32_t>(&val)) {
        if (const auto *desc = DescribeProp(ir_prop); desc &&
                                                      desc->enum_domain != EnumDomain::None &&
                                                      desc->enum_domain != EnumDomain::Icon) {
            if (const auto name = ResolveEnumName(desc->enum_domain, *u)) {
                patch.value = runtime::PropertyValue{std::string(*name)};
                return patch;
            }
            return std::nullopt;
        }
        patch.value = runtime::PropertyValue{detail::UnpackColor(*u)};
        return patch;
    }
    return std::nullopt;
}

bool NodeIsMountedInConditionals(const ir::CompiledPackageIR &ir, const StateStore &state,
                                 const ModelProjectionCache *models, std::uint32_t node_id,
                                 const StructRow *item_row, std::size_t row_index = 0,
                                 std::size_t row_count = 0)
{
    std::uint32_t child = node_id;
    std::uint32_t parent = ir.nodes[node_id].parent;
    while (parent != ir::kInvalidIndex) {
        const auto &pnode = ir.nodes[parent];
        if (pnode.kind == ir::ControlKind::Conditional &&
            pnode.control_flow_index < ir.conditionals.size()) {
            const auto &cond = ir.conditionals[pnode.control_flow_index];
            const ExprEvalContext ctx{ir, state, item_row, row_index, row_count, {}, models};
            const bool taken = EvaluateBoolExpr(ctx, cond.condition_expr);
            const auto range = taken ? cond.then_children : cond.else_children;
            if (child < range.offset || child >= range.offset + range.count) {
                return false;
            }
        }
        child = parent;
        parent = pnode.parent;
    }
    return true;
}

std::vector<std::size_t> CollectVisibleListRows(const ir::CompiledPackageIR &ir,
                                                const StateStore &state,
                                                const ModelProjectionCache *models,
                                                const ir::KeyedListDesc &list_desc)
{
    const auto &rows = detail::ResolveListRows(ir, state, models, list_desc)->rows;
    const std::size_t limit = std::min<std::size_t>(rows.size(), list_desc.max_items);
    std::vector<std::size_t> visible;
    visible.reserve(limit);
    for (std::size_t i = 0; i < limit; ++i) {
        if (list_desc.filter_expr != ir::kInvalidIndex) {
            const ExprEvalContext fctx{ir, state, &rows[i], i, limit, {}, models};
            if (!EvaluateBoolExpr(fctx, list_desc.filter_expr)) {
                continue;
            }
        }
        visible.push_back(i);
    }
    return visible;
}

bool AppendRowPatches(const ir::CompiledPackageIR &ir, const StateStore &state,
                      const ModelProjectionCache *models, std::uint32_t template_node,
                      const ir::DynamicBinding &binding, runtime::DslProperty mapped,
                      std::uint32_t list_idx, std::vector<runtime::NodePatch> &out)
{
    const auto &list_desc = ir.keyed_lists[list_idx];
    if (list_desc.source_kind == ir::ListSourceKind::NestedField) {
        return false;
    }
    const auto &rows = detail::ResolveListRows(ir, state, models, list_desc)->rows;
    const auto visible = CollectVisibleListRows(ir, state, models, list_desc);
    const std::size_t vis_count = visible.size();

    for (std::size_t vi = 0; vi < vis_count; ++vi) {
        const std::size_t raw_idx = visible[vi];
        const StructRow &row = rows[raw_idx];
        if (!NodeIsMountedInConditionals(ir, state, models, template_node, &row, vi, vis_count)) {
            continue;
        }

        const ExprEvalContext ctx{ir, state, &row, vi, vis_count, {}, models};
        const RuntimeValue val = EvaluateExpr(ctx, binding.expr_index);
        const std::int64_t row_key =
            detail::EvaluateRowKey(ir, state, models, list_desc, row, raw_idx, vi, vis_count);
        const std::uint64_t key =
            detail::MakeNodeSourceKey(template_node, true, list_desc.source_slot, row_key);
        auto patch = BuildScenePatch(ir, key, binding.prop, mapped, val);
        if (!patch) {
            return false;
        }
        out.push_back(std::move(*patch));
    }
    return true;
}

struct PatchEvalContext {
    const ir::CompiledPackageIR &ir;
    const StateStore &state;
    const ModelProjectionCache *models;
    const std::vector<std::uint32_t> &node_list_owner;
    std::vector<std::uint8_t> &visited_bindings;
    std::vector<std::uint8_t> &visited_remounts;
    std::vector<runtime::NodePatch> &out;
};

bool EmitRemountPatch(PatchEvalContext &ctx, std::uint32_t node_id)
{
    if (node_id >= ctx.ir.nodes.size() || node_id >= ctx.visited_remounts.size() ||
        ctx.visited_remounts[node_id]) {
        return true;
    }
    ctx.visited_remounts[node_id] = 1;

    const auto &node = ctx.ir.nodes[node_id];
    if (node.key_expr == ir::kInvalidIndex) {
        return true;
    }

    const std::uint32_t list_idx =
        node_id < ctx.node_list_owner.size() ? ctx.node_list_owner[node_id] : ir::kInvalidIndex;
    if (list_idx != ir::kInvalidIndex) {
        const auto &list_desc = ctx.ir.keyed_lists[list_idx];
        if (list_desc.source_kind == ir::ListSourceKind::NestedField) {
            return false;
        }
        const auto &rows = detail::ResolveListRows(ctx.ir, ctx.state, ctx.models, list_desc)->rows;
        const auto visible = CollectVisibleListRows(ctx.ir, ctx.state, ctx.models, list_desc);
        const std::size_t vis_count = visible.size();
        for (std::size_t vi = 0; vi < vis_count; ++vi) {
            const std::size_t raw_idx = visible[vi];
            const StructRow &row = rows[raw_idx];
            if (!NodeIsMountedInConditionals(ctx.ir, ctx.state, ctx.models, node_id, &row, vi,
                                             vis_count)) {
                continue;
            }
            const ExprEvalContext eval_ctx{ctx.ir, ctx.state, &row, vi, vis_count, {}, ctx.models};
            const std::int64_t row_key = detail::EvaluateRowKey(
                ctx.ir, ctx.state, ctx.models, list_desc, row, raw_idx, vi, vis_count);
            runtime::NodePatch patch;
            patch.source_key =
                detail::MakeNodeSourceKey(node_id, true, list_desc.source_slot, row_key);
            patch.value =
                runtime::RemountKeyRef{detail::HashKeyValue(EvaluateExpr(eval_ctx, node.key_expr))};
            ctx.out.push_back(std::move(patch));
        }
        return true;
    }

    if (!NodeIsMountedInConditionals(ctx.ir, ctx.state, ctx.models, node_id, nullptr)) {
        return true;
    }
    const ExprEvalContext eval_ctx{ctx.ir, ctx.state, nullptr, 0U, 0U, {}, ctx.models};
    runtime::NodePatch patch;
    patch.source_key = detail::MakeNodeSourceKey(node_id, false, 0, 0);
    patch.value =
        runtime::RemountKeyRef{detail::HashKeyValue(EvaluateExpr(eval_ctx, node.key_expr))};
    ctx.out.push_back(std::move(patch));
    return true;
}

bool EmitBindingPatch(PatchEvalContext &ctx, std::uint32_t binding_idx)
{
    if (binding_idx >= ctx.ir.dyn_bindings.size() || ctx.visited_bindings[binding_idx]) {
        return true;
    }
    ctx.visited_bindings[binding_idx] = 1;

    const auto &binding = ctx.ir.dyn_bindings[binding_idx];
    const auto mapped = detail::MapPropId(binding.prop);
    if (!mapped) {
        return true;
    }
    if (!IsPatchableDslProperty(*mapped)) {
        return false;
    }

    const std::uint32_t node_id = binding.node_index;
    if (node_id >= ctx.node_list_owner.size()) {
        return false;
    }

    const std::uint32_t list_idx = ctx.node_list_owner[node_id];
    if (list_idx != ir::kInvalidIndex) {
        return AppendRowPatches(ctx.ir, ctx.state, ctx.models, node_id, binding, *mapped, list_idx,
                                ctx.out);
    }

    if (!NodeIsMountedInConditionals(ctx.ir, ctx.state, ctx.models, node_id, nullptr)) {
        return true;
    }

    const ExprEvalContext eval_ctx{ctx.ir, ctx.state, nullptr, 0U, 0U, {}, ctx.models};
    const RuntimeValue val = EvaluateExpr(eval_ctx, binding.expr_index);
    const std::uint64_t key = detail::MakeNodeSourceKey(node_id, false, 0, 0);
    auto patch = BuildScenePatch(ctx.ir, key, binding.prop, *mapped, val);
    if (!patch) {
        return false;
    }
    ctx.out.push_back(std::move(*patch));
    return true;
}

bool EmitKeyedListPatches(PatchEvalContext &ctx,
                          const std::vector<std::vector<std::uint32_t>> &list_bindings,
                          std::uint32_t list_idx)
{
    if (list_idx >= list_bindings.size() || list_idx >= ctx.ir.keyed_lists.size()) {
        return false;
    }
    if (ctx.ir.keyed_lists[list_idx].source_kind == ir::ListSourceKind::NestedField) {
        return false;
    }
    for (const std::uint32_t binding_idx : list_bindings[list_idx]) {
        if (!EmitBindingPatch(ctx, binding_idx)) {
            return false;
        }
    }
    return true;
}

} // namespace

void LumenSession::RebuildPatchIndex()
{
    patch_index_.node_list_owner.clear();
    patch_index_.list_bindings.clear();
    patch_index_.node_has_dynamic_subtree.clear();
    patch_index_.list_has_nested_child_list.clear();
    if (!ir_) {
        return;
    }

    const std::size_t node_count = ir_->nodes.size();
    patch_index_.node_list_owner.assign(node_count, ir::kInvalidIndex);
    patch_index_.list_bindings.resize(ir_->keyed_lists.size());
    patch_index_.node_has_dynamic_subtree.assign(node_count, 0U);
    patch_index_.list_has_nested_child_list.assign(ir_->keyed_lists.size(), 0U);

    // Single O(N) pass: IR nodes are emitted in topological parent-before-child order,
    // with a bounded fallback walk if an out-of-order parent is ever encountered.
    for (std::uint32_t i = 0; i < node_count; ++i) {
        const auto &node = ir_->nodes[i];
        if (node.parent == ir::kInvalidIndex || node.parent >= node_count) {
            continue;
        }
        const auto &pnode = ir_->nodes[node.parent];
        if (pnode.kind == ir::ControlKind::KeyedList &&
            pnode.control_flow_index < ir_->keyed_lists.size()) {
            patch_index_.node_list_owner[i] = pnode.control_flow_index;
        } else if (node.parent < i) {
            patch_index_.node_list_owner[i] = patch_index_.node_list_owner[node.parent];
        } else {
            std::uint32_t cur = node.parent;
            while (cur != ir::kInvalidIndex && cur < node_count) {
                const auto &anc = ir_->nodes[cur];
                if (anc.kind == ir::ControlKind::KeyedList &&
                    anc.control_flow_index < ir_->keyed_lists.size()) {
                    patch_index_.node_list_owner[i] = anc.control_flow_index;
                    break;
                }
                cur = anc.parent;
            }
        }
    }

    for (std::uint32_t i = 0; i < node_count; ++i) {
        const auto kind = ir_->nodes[i].kind;
        if (kind == ir::ControlKind::KeyedList) {
            const std::uint32_t owner_list = patch_index_.node_list_owner[i];
            if (owner_list != ir::kInvalidIndex &&
                owner_list < patch_index_.list_has_nested_child_list.size()) {
                patch_index_.list_has_nested_child_list[owner_list] = 1U;
            }
        }
        if (kind != ir::ControlKind::Conditional && kind != ir::ControlKind::KeyedList) {
            continue;
        }
        std::uint32_t cur = i;
        while (cur != ir::kInvalidIndex && cur < node_count) {
            if (patch_index_.node_has_dynamic_subtree[cur] != 0U) {
                break;
            }
            patch_index_.node_has_dynamic_subtree[cur] = 1U;
            cur = ir_->nodes[cur].parent;
        }
    }

    for (std::uint32_t b_idx = 0; b_idx < ir_->dyn_bindings.size(); ++b_idx) {
        const std::uint32_t node_id = ir_->dyn_bindings[b_idx].node_index;
        if (node_id < node_count) {
            const std::uint32_t list_idx = patch_index_.node_list_owner[node_id];
            if (list_idx != ir::kInvalidIndex && list_idx < patch_index_.list_bindings.size()) {
                patch_index_.list_bindings[list_idx].push_back(b_idx);
            }
        }
    }
}

std::optional<std::vector<runtime::NodePatch>>
LumenSession::EvaluateScenePatches(const BatchDelta &delta) const
{
    if (!ir_ || delta.structure_changed) {
        return std::nullopt;
    }

    std::vector<runtime::NodePatch> out;
    if (delta.dirty_slots.empty()) {
        return out;
    }

    std::vector<std::uint8_t> visited_bindings(ir_->dyn_bindings.size(), 0);
    std::vector<std::uint8_t> visited_remounts(ir_->nodes.size(), 0);
    PatchEvalContext ctx{*ir_,
                         state_,
                         &model_cache_,
                         patch_index_.node_list_owner,
                         visited_bindings,
                         visited_remounts,
                         out};

    for (const std::uint32_t slot_id : delta.dirty_slots) {
        const auto begin = std::lower_bound(
            ir_->slot_deps.begin(), ir_->slot_deps.end(), slot_id,
            [](const ir::SlotDepEdge &edge, std::uint32_t key) { return edge.slot_id < key; });

        for (auto it = begin; it != ir_->slot_deps.end() && it->slot_id == slot_id; ++it) {
            if (it->template_node >= ir_->nodes.size()) {
                continue;
            }
            const auto &node = ir_->nodes[it->template_node];
            if (node.kind == ir::ControlKind::Conditional) {
                continue;
            }
            bool ok = true;
            if (node.kind == ir::ControlKind::KeyedList) {
                ok = EmitKeyedListPatches(ctx, patch_index_.list_bindings, node.control_flow_index);
            } else if (it->binding_index == ir::kInvalidIndex &&
                       node.shared_key_expr != ir::kInvalidIndex) {
                ok = false;
            } else if (it->binding_index == ir::kInvalidIndex &&
                       node.key_expr != ir::kInvalidIndex) {
                ok = EmitRemountPatch(ctx, it->template_node);
            } else {
                ok = EmitBindingPatch(ctx, it->binding_index);
            }
            if (!ok) {
                return std::nullopt;
            }
        }
    }

    return out;
}

} // namespace prism::lumen
