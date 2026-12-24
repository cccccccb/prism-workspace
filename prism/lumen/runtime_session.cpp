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
        const ExprEvalContext ctx{*ir_, state_, nullptr};
        state_.SetScalar(mut.slot_id, EvaluateExpr(ctx, mut.value_expr));
    }
    return CommitStateBatch();
}

std::optional<TypedActionEvent>
LumenSession::ResolveActionCall(std::uint32_t action_call_id, const StructRow *item_row,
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

    const ExprEvalContext ctx{*ir_, state_, item_row};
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
    if (list_desc.source_slot >= ir_->slots.size()) {
        return nullptr;
    }

    const auto &rows = state_.List(list_desc.source_slot).rows;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (detail::EvaluateRowKey(*ir_, state_, list_desc, rows[i], i) == key) {
            return &rows[i];
        }
    }
    return nullptr;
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

    const ExprEvalContext ctx{*ir_, state_, nullptr};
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

    for (const std::uint32_t slot_id : dirty_slots) {
        if (slot_id < ir_->slots.size() && ir_->slots[slot_id].type == ir::ValueType::List) {
            const auto &list_value = state_.List(slot_id);
            for (std::uint32_t list_idx = 0; list_idx < ir_->keyed_lists.size(); ++list_idx) {
                const auto &list_desc = ir_->keyed_lists[list_idx];
                if (list_desc.source_slot == slot_id) {
                    std::vector<std::int64_t> row_keys;
                    row_keys.reserve(list_value.rows.size());
                    for (std::size_t i = 0; i < list_value.rows.size(); ++i) {
                        row_keys.push_back(
                            detail::EvaluateRowKey(*ir_, state_, list_desc, list_value.rows[i], i));
                    }
                    const auto diff = reconciler_.Reconcile(list_idx, list_value, row_keys);
                    if (!diff.added_indices.empty() || !diff.removed_keys.empty() ||
                        diff.order_changed || list_desc.filter_expr != ir::kInvalidIndex) {
                        delta.structure_changed = true;
                    }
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

    const ExprEvalContext ctx{*ir_, state_, nullptr};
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
