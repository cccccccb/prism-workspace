#include "prism/lumen/runtime.hpp"
#include "runtime_blueprint_p.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <unordered_set>
#include <utility>

namespace prism::lumen {

namespace {

constexpr std::array<std::pair<ir::A11yRole, std::string_view>, 15> kRoleNames = {{
    {ir::A11yRole::None, "none"},
    {ir::A11yRole::Window, "window"},
    {ir::A11yRole::Toolbar, "toolbar"},
    {ir::A11yRole::Button, "button"},
    {ir::A11yRole::Tab, "tab"},
    {ir::A11yRole::Textbox, "textbox"},
    {ir::A11yRole::List, "list"},
    {ir::A11yRole::ListItem, "listitem"},
    {ir::A11yRole::Toggle, "toggle"},
    {ir::A11yRole::Slider, "slider"},
    {ir::A11yRole::Status, "status"},
    {ir::A11yRole::Dialog, "dialog"},
    {ir::A11yRole::Menu, "menu"},
    {ir::A11yRole::MenuItem, "menuitem"},
    {ir::A11yRole::Heading, "heading"},
}};

static std::string_view RoleName(ir::A11yRole role) noexcept
{
    for (const auto &[key, name] : kRoleNames) {
        if (key == role) {
            return name;
        }
    }
    return "none";
}

struct SemanticNodeDto {
    std::uint32_t node{0};
    std::string role;
    std::string label;
    std::string action;
    bool selected{false};
};

struct SemanticSnapshotDto {
    std::string app;
    std::uint64_t rev{0};
    std::vector<SemanticNodeDto> nodes;
};

static void to_json(nlohmann::json &j, const SemanticNodeDto &n)
{
    j = nlohmann::json{{"id", n.node}, {"role", n.role}};
    if (!n.label.empty()) {
        j["label"] = n.label;
    }

    if (!n.action.empty()) {
        j["action"] = n.action;
    }

    if (n.selected) {
        j["selected"] = true;
    }
}

static void to_json(nlohmann::json &j, const SemanticSnapshotDto &s)
{
    j = nlohmann::json{{"app", s.app}, {"rev", s.rev}, {"nodes", s.nodes}};
}

static void AppendUnique(std::vector<std::uint32_t> &vec, std::uint32_t val)
{
    if (val != ir::kInvalidIndex && std::find(vec.begin(), vec.end(), val) == vec.end()) {
        vec.push_back(val);
    }
}

static bool AppendResolvedLoopFrame(const ir::CompiledPackageIR &ir, const StateStore &state,
                                    const ModelProjectionCache &models, std::uint32_t step_list_idx,
                                    std::int64_t step_key, std::vector<LoopEvalFrame> &frames)
{
    if (step_list_idx >= ir.keyed_lists.size()) {
        return false;
    }
    const auto &desc = ir.keyed_lists[step_list_idx];
    const auto &rows = detail::ResolveListRows(ir, state, &models, desc, frames)->rows;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (detail::EvaluateRowKey(ir, state, &models, desc, rows[i], i, i, rows.size(), frames) ==
            step_key) {
            frames.push_back({&rows[i], i, rows.size()});
            return true;
        }
    }
    return false;
}

static void ReconcileDirtyKeyedList(const ir::CompiledPackageIR &ir, const StateStore &state,
                                    const ModelProjectionCache &models,
                                    KeyedListReconciler &reconciler,
                                    std::span<const std::uint8_t> list_has_nested_child,
                                    std::uint32_t list_idx, std::vector<std::uint8_t> &checked,
                                    BatchDelta &delta)
{
    if (list_idx >= ir.keyed_lists.size() || checked[list_idx] != 0U) {
        return;
    }
    checked[list_idx] = 1U;
    const auto &list_desc = ir.keyed_lists[list_idx];
    if (list_desc.source_kind == ir::ListSourceKind::NestedField) {
        delta.structure_changed = true;
        return;
    }

    const auto &list_value = *detail::ResolveListRows(ir, state, &models, list_desc);
    std::vector<std::int64_t> row_keys;
    row_keys.reserve(list_value.rows.size());
    for (std::size_t i = 0; i < list_value.rows.size(); ++i) {
        row_keys.push_back(detail::EvaluateRowKey(ir, state, &models, list_desc, list_value.rows[i],
                                                  i, i, list_value.rows.size()));
    }

    const auto diff = reconciler.Reconcile(list_idx, list_value, row_keys);
    const bool has_nested_child =
        list_idx < list_has_nested_child.size() && list_has_nested_child[list_idx] != 0U;
    if (!diff.added_indices.empty() || !diff.removed_keys.empty() || diff.order_changed ||
        list_desc.filter_expr != ir::kInvalidIndex ||
        (has_nested_child && !diff.updated_indices.empty())) {
        delta.structure_changed = true;
    }
}

} // namespace

void LumenSession::RegisterModuleSchema(std::vector<ContractSlotSpec> slots,
                                        std::vector<ContractActionSpec> actions)
{
    binder_.SetModuleSchema(std::move(slots), std::move(actions));
    if (ir_) {
        binder_.Rebind(*ir_);
    }
}

SlotBindResult LumenSession::InstallIR(std::shared_ptr<const ir::CompiledPackageIR> next_ir)
{
    if (!next_ir) {
        return {false, "Cannot install null CompiledPackageIR", 0, 0, 0};
    }

    const SlotBindResult bind = binder_.Rebind(*next_ir);
    if (!bind.ok) {
        // Atomic rollback: keep previous ir_ and state_ untouched on contract conflict.
        return bind;
    }

    const bool had_previous = static_cast<bool>(ir_);
    ir_ = std::move(next_ir);
    if (had_previous) {
        state_.ReplayIntoIR(*ir_);
    } else {
        state_.InitializeForIR(*ir_);
    }
    model_cache_.ResetForIR(ir_.get());
    reconciler_.Reset();
    RebuildPatchIndex();
    ++ir_generation_;
    return bind;
}

SlotBindResult LumenSession::HotReloadSource(std::string_view source, std::string_view uri,
                                             const CompileOptions &options)
{
    try {
        auto compiled = CompileMemory(source, uri, options);
        return InstallIR(std::make_shared<const ir::CompiledPackageIR>(std::move(compiled.ir)));
    } catch (const std::exception &error) {
        return {false, error.what(), 0, 0, 0};
    }
}

SlotBindResult LumenSession::HotReloadFile(const std::filesystem::path &entry_path,
                                           const CompileOptions &options)
{
    try {
        auto compiled = CompileFile(entry_path, options);
        return InstallIR(std::make_shared<const ir::CompiledPackageIR>(std::move(compiled.ir)));
    } catch (const std::exception &error) {
        return {false, error.what(), 0, 0, 0};
    }
}

void LumenSession::BeginStateBatch() noexcept
{
    state_.BeginBatch();
}

bool LumenSession::SetModuleScalar(std::uint32_t local_slot, RuntimeValue value)
{
    const std::uint32_t ir_slot = binder_.MapModuleSlot(local_slot);
    if (ir_slot == ir::kInvalidIndex) {
        return false;
    }
    return state_.SetScalar(ir_slot, std::move(value));
}

bool LumenSession::SetModuleList(std::uint32_t local_slot, ListValue value)
{
    const std::uint32_t ir_slot = binder_.MapModuleSlot(local_slot);
    if (ir_slot == ir::kInvalidIndex) {
        return false;
    }
    return state_.SetList(ir_slot, std::move(value));
}

bool LumenSession::PatchModuleList(std::uint32_t local_slot, ListDelta delta)
{
    const std::uint32_t ir_slot = binder_.MapModuleSlot(local_slot);
    if (ir_slot == ir::kInvalidIndex) {
        return false;
    }

    std::uint32_t key_field_index = ir::kInvalidIndex;
    if (ir_) {
        for (const auto &model : ir_->models) {
            if (model.backing_slot_id == ir_slot) {
                key_field_index = model.key_field_index;
                break;
            }
        }
    }

    return state_.ApplyListDelta(ir_slot, std::move(delta), key_field_index);
}

bool LumenSession::ApplyJsonStatePatch(std::string_view json_text, std::string *diagnostic)
{
    if (!ir_) {
        if (diagnostic) {
            *diagnostic = "No active CompiledPackageIR installed";
        }
        return false;
    }
    return state_.ApplyJsonPatch(*ir_, json_text, diagnostic);
}

BatchDelta LumenSession::CommitStateBatch()
{
    const auto dirty_slots = state_.CommitBatch();
    return ComputeDeltaForSlots(dirty_slots);
}

BatchDelta LumenSession::ApplyLocalMutation(std::uint32_t mutation_id)
{
    if (!ir_ || mutation_id >= ir_->local_mutations.size()) {
        return {};
    }

    const auto &mut = ir_->local_mutations[mutation_id];
    if (mut.slot_id >= ir_->slots.size() || !ir_->slots[mut.slot_id].is_local) {
        return {};
    }

    state_.BeginBatch();
    if (mut.kind == ir::LocalMutationKind::Toggle) {
        const auto &cur = state_.Scalar(mut.slot_id);
        const bool next = !(std::holds_alternative<bool>(cur) && std::get<bool>(cur));
        state_.SetScalar(mut.slot_id, next);
    } else if (mut.value_expr != ir::kInvalidIndex) {
        const ExprEvalContext ctx{*ir_, state_, nullptr, 0U, 0U, {}, &model_cache_};
        state_.SetScalar(mut.slot_id, EvaluateExpr(ctx, mut.value_expr));
    }
    return CommitStateBatch();
}

std::optional<TypedActionEvent>
LumenSession::ResolveActionCallWithFrames(std::uint32_t action_call_id,
                                          std::span<const LoopEvalFrame> frames,
                                          std::optional<std::string_view> edit_text) const
{
    if (!ir_ || action_call_id >= ir_->action_calls.size()) {
        return std::nullopt;
    }

    const auto &call = ir_->action_calls[action_call_id];
    if (call.action_id >= ir_->actions.size()) {
        return std::nullopt;
    }

    TypedActionEvent event;
    event.ir_action_id = call.action_id;
    event.module_action_index = binder_.MapIrAction(call.action_id);
    event.name = std::string(ir_->String(ir_->actions[call.action_id].name));

    const StructRow *inner_row = frames.empty() ? nullptr : frames.back().row;
    const std::size_t inner_idx = frames.empty() ? 0U : frames.back().index;
    const std::size_t inner_cnt = frames.empty() ? 0U : frames.back().count;
    const ExprEvalContext ctx{*ir_, state_, inner_row, inner_idx, inner_cnt, frames, &model_cache_};

    event.args.reserve(call.arg_exprs.count + (edit_text ? 1U : 0U));
    for (std::uint32_t i = 0; i < call.arg_exprs.count; ++i) {
        const std::uint32_t expr_id = ir_->action_arg_exprs[call.arg_exprs.offset + i];
        event.args.push_back(EvaluateExpr(ctx, expr_id));
    }

    if (edit_text) {
        event.args.emplace_back(std::string(*edit_text));
    }

    return event;
}

std::optional<TypedActionEvent>
LumenSession::ResolveActionCall(std::uint32_t action_call_id, const StructRow *item_row,
                                std::optional<std::string_view> edit_text) const
{
    if (item_row) {
        const LoopEvalFrame frame{item_row, 0U, 0U};
        return ResolveActionCallWithFrames(action_call_id, {&frame, 1U}, edit_text);
    }
    return ResolveActionCallWithFrames(action_call_id, {}, edit_text);
}

std::optional<TypedActionEvent>
LumenSession::ResolveControlActionCallWithFrames(std::uint32_t action_call_id,
                                                 const RuntimeValue &control_value,
                                                 std::span<const LoopEvalFrame> frames) const
{
    auto event = ResolveActionCallWithFrames(action_call_id, frames, std::nullopt);
    if (!event) {
        return std::nullopt;
    }

    event->args.push_back(control_value);
    return event;
}

std::optional<TypedActionEvent>
LumenSession::ResolveControlActionCall(std::uint32_t action_call_id,
                                       const RuntimeValue &control_value,
                                       const StructRow *item_row) const
{
    auto event = ResolveActionCall(action_call_id, item_row, std::nullopt);
    if (!event) {
        return std::nullopt;
    }

    event->args.push_back(control_value);
    return event;
}

const StructRow *LumenSession::FindListRowForList(std::uint32_t list_idx,
                                                  std::int64_t key) const noexcept
{
    if (!ir_ || list_idx >= ir_->keyed_lists.size()) {
        return nullptr;
    }

    const auto &list_desc = ir_->keyed_lists[list_idx];
    if (list_desc.source_kind == ir::ListSourceKind::NestedField) {
        return nullptr;
    }

    const auto &rows = detail::ResolveListRows(*ir_, state_, &model_cache_, list_desc)->rows;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (detail::EvaluateRowKey(*ir_, state_, &model_cache_, list_desc, rows[i], i, i,
                                   rows.size()) == key) {
            return &rows[i];
        }
    }
    return nullptr;
}

std::vector<LoopEvalFrame>
LumenSession::ResolveEventLoopFrames(std::uint32_t list_idx, std::uint32_t list_slot,
                                     std::int64_t row_key,
                                     std::span<const LoopRowLocator> parent_rows) const
{
    std::vector<LoopEvalFrame> frames;
    if (!ir_) {
        return frames;
    }

    frames.reserve(parent_rows.size() + 1U);
    for (const auto &parent : parent_rows) {
        if (!AppendResolvedLoopFrame(*ir_, state_, model_cache_, parent.list_index, parent.row_key,
                                     frames)) {
            frames.clear();
            return frames;
        }
    }

    if (!AppendResolvedLoopFrame(*ir_, state_, model_cache_, list_idx, row_key, frames) &&
        parent_rows.empty()) {
        if (const auto *fallback = FindListRow(list_slot, row_key)) {
            frames.push_back({fallback, 0U, 0U});
        }
    }

    return frames;
}

const StructRow *LumenSession::FindListRow(std::uint32_t slot_id, std::int64_t key) const noexcept
{
    if (!ir_ || slot_id >= ir_->slots.size()) {
        return nullptr;
    }

    for (std::uint32_t list_idx = 0; list_idx < ir_->keyed_lists.size(); ++list_idx) {
        if (ir_->keyed_lists[list_idx].source_slot == slot_id) {
            if (const auto *found = FindListRowForList(list_idx, key)) {
                return found;
            }
        }
    }

    const auto &rows = state_.List(slot_id).rows;
    for (const auto &row : rows) {
        if (row.key == key) {
            return &row;
        }
    }

    return nullptr;
}

std::optional<TypedActionEvent> LumenSession::ResolveNamedAction(std::string_view action_name,
                                                                 std::vector<RuntimeValue> args,
                                                                 std::string *diagnostic) const
{
    if (!ir_) {
        if (diagnostic) {
            *diagnostic = "No active Lumen IR installed";
        }
        return std::nullopt;
    }

    std::uint32_t found_idx = ir::kInvalidIndex;
    for (std::uint32_t i = 0; i < ir_->actions.size(); ++i) {
        if (ir_->String(ir_->actions[i].name) == action_name) {
            found_idx = i;
            break;
        }
    }

    if (found_idx == ir::kInvalidIndex) {
        if (diagnostic) {
            *diagnostic = "Unknown action '" + std::string(action_name) + "'";
        }
        return std::nullopt;
    }

    const auto &desc = ir_->actions[found_idx];
    if (args.size() != desc.params.count) {
        if (diagnostic) {
            *diagnostic = "Action '" + std::string(action_name) + "' expects " +
                          std::to_string(desc.params.count) + " argument(s), got " +
                          std::to_string(args.size());
        }
        return std::nullopt;
    }

    for (std::uint32_t i = 0; i < desc.params.count; ++i) {
        const std::uint32_t pidx = desc.params.offset + i;
        if (pidx >= ir_->action_params.size()) {
            break;
        }

        const ir::ValueType expected = ir_->action_params[pidx].type;
        const bool ok_type =
            (expected == ir::ValueType::String && std::holds_alternative<std::string>(args[i])) ||
            (expected == ir::ValueType::Number && std::holds_alternative<double>(args[i])) ||
            (expected == ir::ValueType::Bool && std::holds_alternative<bool>(args[i]));
        if (!ok_type) {
            if (diagnostic) {
                *diagnostic = "Type mismatch for argument " + std::to_string(i) + " of action '" +
                              std::string(action_name) + "'";
            }
            return std::nullopt;
        }
    }

    const std::uint32_t module_idx = binder_.MapIrAction(found_idx);
    if (module_idx == ir::kInvalidIndex) {
        if (diagnostic) {
            *diagnostic = "Action '" + std::string(action_name) +
                          "' is not bound to the active business module";
        }
        return std::nullopt;
    }

    TypedActionEvent event;
    event.ir_action_id = found_idx;
    event.module_action_index = module_idx;
    event.name = std::string(action_name);
    event.args = std::move(args);
    return event;
}

std::vector<NodePropPatch> LumenSession::EvaluateDirtyPatches(const BatchDelta &delta) const
{
    std::vector<NodePropPatch> patches;
    if (!ir_ || delta.structure_changed || delta.dirty_slots.empty()) {
        return patches;
    }

    const ExprEvalContext ctx{*ir_, state_, nullptr, 0U, 0U, {}, &model_cache_};
    std::unordered_set<std::uint64_t> seen_bindings;

    for (const std::uint32_t slot_id : delta.dirty_slots) {
        const auto begin = std::lower_bound(
            ir_->slot_deps.begin(), ir_->slot_deps.end(), slot_id,
            [](const ir::SlotDepEdge &edge, std::uint32_t key) { return edge.slot_id < key; });

        for (auto it = begin; it != ir_->slot_deps.end() && it->slot_id == slot_id; ++it) {
            if (it->template_node >= ir_->nodes.size()) {
                continue;
            }
            const auto kind = ir_->nodes[it->template_node].kind;
            if (kind == ir::ControlKind::Conditional || kind == ir::ControlKind::KeyedList) {
                continue;
            }
            if (it->binding_index >= ir_->dyn_bindings.size()) {
                continue;
            }

            const std::uint64_t dedup_key =
                (static_cast<std::uint64_t>(it->template_node) << 32U) | it->binding_index;
            if (!seen_bindings.insert(dedup_key).second) {
                continue;
            }

            const auto &binding = ir_->dyn_bindings[it->binding_index];
            patches.push_back({it->template_node, binding.prop,
                               EvaluateExpr(ctx, binding.expr_index),
                               (static_cast<std::uint64_t>(it->template_node) + 1ULL) << 32U});
        }
    }

    return patches;
}

BatchDelta LumenSession::ComputeDeltaForSlots(std::span<const std::uint32_t> dirty_slots)
{
    BatchDelta delta;
    if (!ir_ || dirty_slots.empty()) {
        return delta;
    }

    delta.dirty_slots.assign(dirty_slots.begin(), dirty_slots.end());
    model_cache_.InvalidateForSlots(*ir_, dirty_slots, state_.Revision());

    std::vector<std::uint8_t> checked_lists(ir_->keyed_lists.size(), 0U);

    for (const std::uint32_t slot_id : dirty_slots) {
        if (slot_id < ir_->slots.size() && ir_->slots[slot_id].type == ir::ValueType::List) {
            for (std::uint32_t list_idx = 0; list_idx < ir_->keyed_lists.size(); ++list_idx) {
                if (ir_->keyed_lists[list_idx].source_slot == slot_id) {
                    ReconcileDirtyKeyedList(*ir_, state_, model_cache_, reconciler_,
                                            patch_index_.list_has_nested_child_list, list_idx,
                                            checked_lists, delta);
                }
            }
        }

        const auto begin = std::lower_bound(
            ir_->slot_deps.begin(), ir_->slot_deps.end(), slot_id,
            [](const ir::SlotDepEdge &edge, std::uint32_t key) { return edge.slot_id < key; });

        for (auto it = begin; it != ir_->slot_deps.end() && it->slot_id == slot_id; ++it) {
            delta.impact = delta.impact | it->impact;
            AppendUnique(delta.dirty_chunks, it->chunk_id);
            if (it->template_node < ir_->nodes.size()) {
                const auto &tnode = ir_->nodes[it->template_node];
                if (tnode.kind == ir::ControlKind::KeyedList) {
                    ReconcileDirtyKeyedList(*ir_, state_, model_cache_, reconciler_,
                                            patch_index_.list_has_nested_child_list,
                                            tnode.control_flow_index, checked_lists, delta);
                }
                const bool dynamic_key_remount =
                    it->binding_index == ir::kInvalidIndex && tnode.key_expr != ir::kInvalidIndex &&
                    (it->template_node >= patch_index_.node_has_dynamic_subtree.size() ||
                     patch_index_.node_has_dynamic_subtree[it->template_node] != 0U);
                if (tnode.kind == ir::ControlKind::Conditional || dynamic_key_remount) {
                    delta.structure_changed = true;
                }
            }
        }
    }

    return delta;
}

SemanticSnapshot LumenSession::CaptureSemanticSnapshot() const
{
    SemanticSnapshot snap;
    if (!ir_) {
        return snap;
    }

    snap.app_name = std::string(ir_->String(ir_->app_name));
    snap.state_revision = state_.Revision();
    snap.nodes.reserve(ir_->semantic_nodes.size());

    const ExprEvalContext ctx{*ir_, state_, nullptr, 0U, 0U, {}, &model_cache_};
    for (const auto &desc : ir_->semantic_nodes) {
        SemanticSnapshotNode out;
        out.template_node = desc.template_node;
        out.role = desc.role;

        if (desc.dynamic_label_expr != ir::kInvalidIndex) {
            out.label = FormatRuntimeValue(EvaluateExpr(ctx, desc.dynamic_label_expr));
        } else {
            out.label = std::string(ir_->String(desc.static_label));
        }

        if (desc.action_call_index != ir::kInvalidIndex &&
            desc.action_call_index < ir_->action_calls.size()) {
            const std::uint32_t act_id = ir_->action_calls[desc.action_call_index].action_id;
            if (act_id < ir_->actions.size()) {
                out.action_name = std::string(ir_->String(ir_->actions[act_id].name));
            }
        }

        if (desc.selected_expr != ir::kInvalidIndex) {
            out.selected = EvaluateBoolExpr(ctx, desc.selected_expr);
        }

        snap.nodes.push_back(std::move(out));
    }

    return snap;
}

std::string FormatSemanticSnapshotJson(const SemanticSnapshot &snapshot)
{
    SemanticSnapshotDto dto;
    dto.app = snapshot.app_name;
    dto.rev = snapshot.state_revision;
    dto.nodes.reserve(snapshot.nodes.size());

    for (const auto &node : snapshot.nodes) {
        dto.nodes.push_back({node.template_node, std::string(RoleName(node.role)), node.label,
                             node.action_name, node.selected});
    }

    return nlohmann::json(dto).dump();
}

} // namespace prism::lumen
