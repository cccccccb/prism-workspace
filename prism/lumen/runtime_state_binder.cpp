#include "prism/lumen/runtime.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace prism::lumen {

namespace {

static RuntimeValue ScalarFromInitial(const ir::CompiledPackageIR &ir, const ir::SlotDesc &slot)
{
    const auto &init = slot.initial_value;
    if (init.kind == ir::ValueKind::Number) {
        return init.number_value;
    }

    if (init.kind == ir::ValueKind::Bool) {
        return init.u32_a != 0U;
    }

    if (init.kind == ir::ValueKind::String) {
        return std::string(ir.String({init.u32_a, init.u32_b}));
    }

    if (init.kind == ir::ValueKind::Color) {
        return init.u32_a;
    }

    if (slot.type == ir::ValueType::Number) {
        return 0.0;
    }

    if (slot.type == ir::ValueType::Bool) {
        return false;
    }

    if (slot.type == ir::ValueType::String || slot.type == ir::ValueType::Icon) {
        return std::string{};
    }

    return {};
}

static bool ValueMatchesType(const RuntimeValue &val, ir::ValueType type) noexcept
{
    if (type == ir::ValueType::String || type == ir::ValueType::Icon) {
        return std::holds_alternative<std::string>(val);
    }

    if (type == ir::ValueType::Number) {
        return std::holds_alternative<double>(val);
    }

    if (type == ir::ValueType::Bool) {
        return std::holds_alternative<bool>(val);
    }

    if (type == ir::ValueType::Color) {
        return std::holds_alternative<std::uint32_t>(val);
    }

    return true;
}

static bool ParseJsonScalar(const nlohmann::json &j, ir::ValueType type, RuntimeValue &out)
{
    if ((type == ir::ValueType::String || type == ir::ValueType::Icon) && j.is_string()) {
        out = j.get<std::string>();
        return true;
    }

    if (type == ir::ValueType::Number && j.is_number()) {
        out = j.get<double>();
        return true;
    }

    if (type == ir::ValueType::Bool && j.is_boolean()) {
        out = j.get<bool>();
        return true;
    }

    if (type == ir::ValueType::Color && j.is_number_unsigned()) {
        out = j.get<std::uint32_t>();
        return true;
    }

    return false;
}

static bool ParseJsonList(const ir::CompiledPackageIR &ir, const nlohmann::json &arr,
                          std::uint32_t struct_layout, std::string_view context_name,
                          ListValue &out, std::string *diagnostic, int depth = 0)
{
    if (depth > 4 || !arr.is_array() || struct_layout >= ir.struct_layouts.size()) {
        if (diagnostic) {
            *diagnostic = "List '" + std::string(context_name) + "' requires a valid JSON array";
        }
        return false;
    }

    const auto &layout = ir.struct_layouts[struct_layout];
    out.rows.clear();
    out.rows.reserve(arr.size());
    std::int64_t synthetic_key = 0;

    for (const auto &row_json : arr) {
        if (!row_json.is_object()) {
            return false;
        }
        StructRow row;
        row.key = synthetic_key++;
        row.fields.resize(layout.fields.count);

        for (std::uint32_t f = 0; f < layout.fields.count; ++f) {
            const auto &fdesc = ir.struct_fields[layout.fields.offset + f];
            const std::string fname(ir.String(fdesc.name));
            const auto fit = row_json.find(fname);
            if (fit == row_json.end()) {
                continue;
            }
            if (fdesc.type == ir::ValueType::List) {
                auto nested = std::make_shared<ListValue>();
                if (!ParseJsonList(ir, *fit, fdesc.nested_struct, fname, *nested, diagnostic,
                                   depth + 1)) {
                    return false;
                }
                row.fields[f] = NestedListValue{std::move(nested)};
                continue;
            }
            RuntimeValue val;
            if (!ParseJsonScalar(*fit, fdesc.type, val)) {
                if (diagnostic) {
                    *diagnostic = "Field '" + fname + "' type mismatch in list '" +
                                  std::string(context_name) + "'";
                }
                return false;
            }

            if (f == 0 && fdesc.type == ir::ValueType::Number) {
                row.key = static_cast<std::int64_t>(std::get<double>(val));
            } else if (f == 0 && fdesc.type == ir::ValueType::String) {
                row.has_string_key = true;
                row.string_key = std::get<std::string>(val);
            }
            row.fields[f] = std::move(val);
        }
        out.rows.push_back(std::move(row));
    }
    return true;
}

static void SyncRowKeyFromField(StructRow &row, std::uint32_t key_field_index)
{
    if (key_field_index == ir::kInvalidIndex || key_field_index >= row.fields.size()) {
        return;
    }
    if (const auto *s = std::get_if<std::string>(&row.fields[key_field_index])) {
        row.has_string_key = true;
        row.string_key = *s;
    } else if (const auto *n = std::get_if<double>(&row.fields[key_field_index])) {
        row.has_string_key = false;
        row.string_key.clear();
        row.key = static_cast<std::int64_t>(std::llround(*n));
    }
}

static bool RowMatchesDeltaKey(const StructRow &row, std::uint32_t key_field_index,
                               bool has_string_key, std::string_view string_key,
                               std::int64_t numeric_key) noexcept
{
    if (has_string_key) {
        if (row.has_string_key && row.string_key == string_key) {
            return true;
        }
        if (key_field_index != ir::kInvalidIndex && key_field_index < row.fields.size()) {
            if (const auto *s = std::get_if<std::string>(&row.fields[key_field_index])) {
                return *s == string_key;
            }
        }
        return false;
    }

    if (!row.has_string_key && row.key == numeric_key) {
        return true;
    }
    if (key_field_index != ir::kInvalidIndex && key_field_index < row.fields.size()) {
        if (const auto *n = std::get_if<double>(&row.fields[key_field_index])) {
            return static_cast<std::int64_t>(std::llround(*n)) == numeric_key;
        }
    }
    return false;
}

} // namespace

void StateStore::InitializeForIR(const ir::CompiledPackageIR &ir)
{
    slot_names_.clear();
    slot_types_.clear();
    scalars_.clear();
    lists_.clear();
    pending_dirty_.clear();

    slot_names_.reserve(ir.slots.size());
    slot_types_.reserve(ir.slots.size());
    scalars_.resize(ir.slots.size());
    lists_.resize(ir.slots.size());

    for (std::size_t i = 0; i < ir.slots.size(); ++i) {
        const auto &slot = ir.slots[i];
        const std::string name(ir.String(slot.name));
        slot_names_.push_back(name);
        slot_types_.push_back(slot.type);

        if (slot.type == ir::ValueType::List) {
            lists_[i] = {};
            named_lists_.try_emplace(name, ListValue{});
        } else {
            const RuntimeValue initial = ScalarFromInitial(ir, slot);
            scalars_[i] = initial;
            named_scalars_.try_emplace(name, initial);
        }
    }
}

void StateStore::ReplayIntoIR(const ir::CompiledPackageIR &new_ir)
{
    slot_names_.clear();
    slot_types_.clear();
    scalars_.assign(new_ir.slots.size(), RuntimeValue{});
    lists_.assign(new_ir.slots.size(), ListValue{});
    pending_dirty_.clear();

    slot_names_.reserve(new_ir.slots.size());
    slot_types_.reserve(new_ir.slots.size());

    for (std::size_t i = 0; i < new_ir.slots.size(); ++i) {
        const auto &slot = new_ir.slots[i];
        const std::string name(new_ir.String(slot.name));
        slot_names_.push_back(name);
        slot_types_.push_back(slot.type);

        if (slot.type == ir::ValueType::List) {
            if (const auto it = named_lists_.find(name); it != named_lists_.end()) {
                lists_[i] = it->second;
            }
            continue;
        }

        const auto it = named_scalars_.find(name);
        if (it != named_scalars_.end() && ValueMatchesType(it->second, slot.type)) {
            scalars_[i] = it->second;
        } else {
            const RuntimeValue initial = ScalarFromInitial(new_ir, slot);
            scalars_[i] = initial;
            named_scalars_[name] = initial;
        }
    }
    ++revision_;
}

void StateStore::BeginBatch() noexcept
{
    ++batch_depth_;
}

std::vector<std::uint32_t> StateStore::CommitBatch()
{
    if (batch_depth_ > 0) {
        --batch_depth_;
    }

    if (batch_depth_ > 0) {
        return {};
    }

    std::vector<std::uint32_t> dirty = std::move(pending_dirty_);
    pending_dirty_.clear();
    if (!dirty.empty()) {
        ++revision_;
    }
    return dirty;
}

void StateStore::RecordDirty(std::uint32_t ir_slot_id)
{
    if (std::find(pending_dirty_.begin(), pending_dirty_.end(), ir_slot_id) ==
        pending_dirty_.end()) {
        pending_dirty_.push_back(ir_slot_id);
    }
}

bool StateStore::SetScalar(std::uint32_t ir_slot_id, RuntimeValue value)
{
    if (ir_slot_id >= scalars_.size() || slot_types_[ir_slot_id] == ir::ValueType::List) {
        return false;
    }

    if (!ValueMatchesType(value, slot_types_[ir_slot_id])) {
        return false;
    }

    if (scalars_[ir_slot_id] == value) {
        return false;
    }

    scalars_[ir_slot_id] = value;
    named_scalars_[slot_names_[ir_slot_id]] = std::move(value);
    RecordDirty(ir_slot_id);
    if (batch_depth_ == 0) {
        ++revision_;
    }
    return true;
}

bool StateStore::SetList(std::uint32_t ir_slot_id, ListValue value)
{
    if (ir_slot_id >= lists_.size() || slot_types_[ir_slot_id] != ir::ValueType::List) {
        return false;
    }

    if (lists_[ir_slot_id] == value) {
        return false;
    }

    lists_[ir_slot_id] = value;
    named_lists_[slot_names_[ir_slot_id]] = std::move(value);
    RecordDirty(ir_slot_id);
    if (batch_depth_ == 0) {
        ++revision_;
    }
    return true;
}

bool StateStore::ApplyListDelta(std::uint32_t ir_slot_id, ListDelta delta,
                                std::uint32_t key_field_index)
{
    if (ir_slot_id >= lists_.size() || slot_types_[ir_slot_id] != ir::ValueType::List) {
        return false;
    }

    auto &rows = lists_[ir_slot_id].rows;
    bool changed = false;

    switch (delta.op) {
    case ListDeltaOp::ReplaceAll: {
        ListValue next;
        next.rows = std::move(delta.rows);
        for (auto &row : next.rows) {
            SyncRowKeyFromField(row, key_field_index);
        }
        return SetList(ir_slot_id, std::move(next));
    }
    case ListDeltaOp::Clear: {
        if (rows.empty()) {
            return false;
        }
        rows.clear();
        changed = true;
        break;
    }
    case ListDeltaOp::Upsert: {
        for (auto &incoming : delta.rows) {
            SyncRowKeyFromField(incoming, key_field_index);
            const bool use_str = incoming.has_string_key || delta.has_string_key;
            const std::string_view key_str = incoming.has_string_key
                                                 ? std::string_view(incoming.string_key)
                                                 : std::string_view(delta.string_key);
            const std::int64_t key_num = incoming.has_string_key ? 0 : incoming.key;

            auto it = rows.end();
            for (auto cur = rows.begin(); cur != rows.end(); ++cur) {
                if (RowMatchesDeltaKey(*cur, key_field_index, use_str, key_str, key_num)) {
                    it = cur;
                    break;
                }
            }

            if (it != rows.end()) {
                if (*it != incoming) {
                    *it = std::move(incoming);
                    changed = true;
                }
            } else if (delta.target_index != ir::kInvalidIndex &&
                       delta.target_index < rows.size()) {
                rows.insert(rows.begin() + static_cast<std::ptrdiff_t>(delta.target_index),
                            std::move(incoming));
                changed = true;
            } else {
                rows.push_back(std::move(incoming));
                changed = true;
            }
        }
        break;
    }
    case ListDeltaOp::Remove: {
        for (auto it = rows.begin(); it != rows.end();) {
            if (RowMatchesDeltaKey(*it, key_field_index, delta.has_string_key, delta.string_key,
                                   delta.key)) {
                it = rows.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
        break;
    }
    case ListDeltaOp::Move: {
        if (rows.size() < 2U) {
            return false;
        }
        std::size_t found = rows.size();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (RowMatchesDeltaKey(rows[i], key_field_index, delta.has_string_key, delta.string_key,
                                   delta.key)) {
                found = i;
                break;
            }
        }
        if (found >= rows.size()) {
            return false;
        }
        const std::size_t dst = std::min<std::size_t>(delta.target_index, rows.size() - 1U);
        if (found == dst) {
            return false;
        }
        if (found < dst) {
            std::rotate(rows.begin() + static_cast<std::ptrdiff_t>(found),
                        rows.begin() + static_cast<std::ptrdiff_t>(found + 1U),
                        rows.begin() + static_cast<std::ptrdiff_t>(dst + 1U));
        } else {
            std::rotate(rows.begin() + static_cast<std::ptrdiff_t>(dst),
                        rows.begin() + static_cast<std::ptrdiff_t>(found),
                        rows.begin() + static_cast<std::ptrdiff_t>(found + 1U));
        }
        changed = true;
        break;
    }
    }

    if (!changed) {
        return false;
    }

    named_lists_[slot_names_[ir_slot_id]] = lists_[ir_slot_id];
    RecordDirty(ir_slot_id);
    if (batch_depth_ == 0) {
        ++revision_;
    }
    return true;
}

bool StateStore::ApplyJsonPatch(const ir::CompiledPackageIR &ir, std::string_view json_text,
                                std::string *diagnostic)
{
    const auto parsed = nlohmann::json::parse(json_text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        if (diagnostic) {
            *diagnostic = "JSON state patch must be a valid JSON object";
        }
        return false;
    }

    bool changed = false;
    for (std::uint32_t i = 0; i < ir.slots.size(); ++i) {
        const std::string key(ir.String(ir.slots[i].name));
        const auto it = parsed.find(key);
        if (it == parsed.end()) {
            continue;
        }

        if (ir.slots[i].type == ir::ValueType::List) {
            ListValue list;
            if (!ParseJsonList(ir, *it, ir.slots[i].struct_layout, key, list, diagnostic)) {
                return false;
            }
            changed = SetList(i, std::move(list)) || changed;
            continue;
        }

        RuntimeValue val;
        if (!ParseJsonScalar(*it, ir.slots[i].type, val)) {
            if (diagnostic) {
                *diagnostic = "Type mismatch for JSON slot '" + key + "'";
            }
            return false;
        }
        changed = SetScalar(i, std::move(val)) || changed;
    }

    return changed;
}

const RuntimeValue &StateStore::Scalar(std::uint32_t ir_slot_id) const
{
    static const RuntimeValue kEmpty{};
    return ir_slot_id < scalars_.size() ? scalars_[ir_slot_id] : kEmpty;
}

const ListValue &StateStore::List(std::uint32_t ir_slot_id) const
{
    static const ListValue kEmpty{};
    return ir_slot_id < lists_.size() ? lists_[ir_slot_id] : kEmpty;
}

void SlotBinder::SetModuleSchema(std::vector<ContractSlotSpec> slots,
                                 std::vector<ContractActionSpec> actions)
{
    module_slots_ = std::move(slots);
    module_actions_ = std::move(actions);
}

SlotBindResult SlotBinder::Rebind(const ir::CompiledPackageIR &ir)
{
    SlotBindResult result;
    std::vector<std::uint32_t> next_slots(module_slots_.size(), ir::kInvalidIndex);
    std::vector<std::uint32_t> next_actions(ir.actions.size(), ir::kInvalidIndex);

    for (std::size_t i = 0; i < module_slots_.size(); ++i) {
        const auto &spec = module_slots_[i];
        bool found = false;

        for (std::uint32_t ir_id = 0; ir_id < ir.slots.size(); ++ir_id) {
            const auto &ir_slot = ir.slots[ir_id];
            if (ir.String(ir_slot.name) != spec.name) {
                continue;
            }
            found = true;
            if (ir_slot.type != spec.type) {
                result.ok = false;
                result.diagnostic = "Hot-reload type conflict on slot '" + spec.name + "'";
                return result;
            }

            if (spec.type == ir::ValueType::List && !spec.struct_name.empty()) {
                const auto layout_id = ir_slot.struct_layout;
                if (layout_id >= ir.struct_layouts.size() ||
                    ir.String(ir.struct_layouts[layout_id].name) != spec.struct_name) {
                    result.ok = false;
                    result.diagnostic =
                        "Hot-reload list struct conflict on slot '" + spec.name + "'";
                    return result;
                }
            }
            next_slots[i] = ir_id;
            ++result.bound_slots;
            break;
        }

        if (!found) {
            ++result.unbound_slots;
        }
    }

    for (std::size_t ir_act = 0; ir_act < ir.actions.size(); ++ir_act) {
        const auto ir_name = ir.String(ir.actions[ir_act].name);
        for (std::uint32_t mod_act = 0; mod_act < module_actions_.size(); ++mod_act) {
            if (module_actions_[mod_act].name != ir_name) {
                continue;
            }

            if (module_actions_[mod_act].param_count != ir.actions[ir_act].params.count) {
                result.ok = false;
                result.diagnostic =
                    "Hot-reload param count conflict on action '" + std::string(ir_name) + "'";
                return result;
            }
            next_actions[ir_act] = mod_act;
            ++result.bound_actions;
            break;
        }
    }

    module_to_ir_slot_ = std::move(next_slots);
    ir_to_module_action_ = std::move(next_actions);
    return result;
}

std::uint32_t SlotBinder::MapModuleSlot(std::uint32_t local_slot) const noexcept
{
    return local_slot < module_to_ir_slot_.size() ? module_to_ir_slot_[local_slot]
                                                  : ir::kInvalidIndex;
}

std::uint32_t SlotBinder::MapIrAction(std::uint32_t ir_action) const noexcept
{
    return ir_action < ir_to_module_action_.size() ? ir_to_module_action_[ir_action]
                                                   : ir::kInvalidIndex;
}

KeyedListDiff KeyedListReconciler::Reconcile(std::uint32_t list_id, const ListValue &next_rows,
                                             std::span<const std::int64_t> row_keys)
{
    std::vector<std::int64_t> next_keys;
    next_keys.reserve(next_rows.rows.size());
    if (row_keys.size() == next_rows.rows.size()) {
        next_keys.assign(row_keys.begin(), row_keys.end());
    } else {
        for (const auto &row : next_rows.rows) {
            next_keys.push_back(row.key);
        }
    }

    KeyedListDiff diff;
    const auto prev_it = previous_lists_.find(list_id);
    if (prev_it == previous_lists_.end()) {
        for (std::size_t i = 0; i < next_rows.rows.size(); ++i) {
            diff.added_indices.push_back(i);
        }
        previous_lists_[list_id] = CachedList{next_rows, std::move(next_keys)};
        return diff;
    }

    const auto &prev_rows = prev_it->second.value.rows;
    const auto &prev_keys = prev_it->second.keys;
    std::unordered_map<std::int64_t, std::size_t> prev_index;
    prev_index.reserve(prev_rows.size());
    for (std::size_t i = 0; i < prev_rows.size(); ++i) {
        prev_index.emplace(prev_keys[i], i);
    }

    std::unordered_set<std::int64_t> seen_keys;
    seen_keys.reserve(next_rows.rows.size());
    std::size_t last_prev_pos = 0;

    for (std::size_t i = 0; i < next_rows.rows.size(); ++i) {
        const auto &row = next_rows.rows[i];
        const std::int64_t key = next_keys[i];
        seen_keys.insert(key);
        const auto pit = prev_index.find(key);
        if (pit == prev_index.end()) {
            diff.added_indices.push_back(i);
        } else {
            if (pit->second < last_prev_pos) {
                diff.order_changed = true;
            }
            last_prev_pos = pit->second;
            if (prev_rows[pit->second].fields != row.fields) {
                diff.updated_indices.push_back(i);
            }
        }
    }

    for (std::size_t i = 0; i < prev_rows.size(); ++i) {
        if (!seen_keys.contains(prev_keys[i])) {
            diff.removed_keys.push_back(prev_keys[i]);
        }
    }

    previous_lists_[list_id] = CachedList{next_rows, std::move(next_keys)};
    return diff;
}

void KeyedListReconciler::Reset() noexcept
{
    previous_lists_.clear();
}

} // namespace prism::lumen
