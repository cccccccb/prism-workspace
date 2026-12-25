#pragma once

#include "prism/ir/compiled_package_ir.hpp"
#include "prism/lumen/compiler.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace prism::runtime {
struct Blueprint;
struct NodePatch;
} // namespace prism::runtime

#define PRISM_LUMEN_THEME_TOKEN_PREFIX "@"

namespace prism::lumen {

struct GradientId {
    std::uint32_t index{ir::kInvalidIndex};

    bool operator==(const GradientId &) const = default;
};

struct ListValue;

struct NestedListValue {
    std::shared_ptr<const ListValue> value;

    bool operator==(const NestedListValue &other) const noexcept;
};

using RuntimeValue = std::variant<std::monostate, double, bool, std::string, std::uint32_t,
                                  GradientId, NestedListValue>;

struct StructRow {
    std::int64_t key{0};
    std::string string_key;
    bool has_string_key{false};
    std::vector<RuntimeValue> fields;

    bool operator==(const StructRow &) const = default;
};

struct ListValue {
    std::vector<StructRow> rows;

    bool operator==(const ListValue &) const = default;
};

inline bool NestedListValue::operator==(const NestedListValue &other) const noexcept
{
    if (value == other.value) {
        return true;
    }
    const bool a_empty = !value || value->rows.empty();
    const bool b_empty = !other.value || other.value->rows.empty();
    if (a_empty && b_empty) {
        return true;
    }
    if (!value || !other.value) {
        return false;
    }
    return *value == *other.value;
}

enum class ListDeltaOp : std::uint8_t {
    ReplaceAll = 0,
    Upsert = 1,
    Remove = 2,
    Move = 3,
    Clear = 4,
};

struct ListDelta {
    ListDeltaOp op{ListDeltaOp::ReplaceAll};
    std::int64_t key{0};
    std::string string_key;
    bool has_string_key{false};
    std::uint32_t target_index{ir::kInvalidIndex};
    std::vector<StructRow> rows;
};

struct LoopEvalFrame {
    const StructRow *row{nullptr};
    std::size_t index{0};
    std::size_t count{0};
};

struct LoopRowLocator {
    std::uint32_t list_index{0};
    std::int64_t row_key{0};
};

struct KeyedListDiff {
    std::vector<std::size_t> added_indices;
    std::vector<std::size_t> updated_indices;
    std::vector<std::int64_t> removed_keys;
    bool order_changed{false};
};

struct ContractSlotSpec {
    std::string name;
    ir::ValueType type{ir::ValueType::Void};
    std::string struct_name;
};

struct ContractActionSpec {
    std::string name;
    std::uint32_t param_count{0};
};

struct SlotBindResult {
    bool ok{true};
    std::string diagnostic;
    std::size_t bound_slots{0};
    std::size_t unbound_slots{0};
    std::size_t bound_actions{0};
};

struct BatchDelta {
    ir::ImpactFlags impact{ir::ImpactFlags::None};
    std::vector<std::uint32_t> dirty_slots;
    std::vector<std::uint32_t> dirty_chunks;
    bool structure_changed{false};
};

struct NodePropPatch {
    std::uint32_t template_node{ir::kInvalidIndex};
    ir::PropId prop{ir::PropId::Width};
    RuntimeValue value;
    std::uint64_t source_key{0};
};

struct TypedActionEvent {
    std::uint32_t ir_action_id{ir::kInvalidIndex};
    std::uint32_t module_action_index{ir::kInvalidIndex};
    std::string name;
    std::vector<RuntimeValue> args;
};

struct SemanticSnapshotNode {
    std::uint32_t template_node{ir::kInvalidIndex};
    ir::A11yRole role{ir::A11yRole::None};
    std::string label;
    std::string action_name;
    bool selected{false};
};

struct SemanticSnapshot {
    std::string app_name;
    std::uint64_t state_revision{0};
    std::vector<SemanticSnapshotNode> nodes;
};

class StateStore {
public:
    void InitializeForIR(const ir::CompiledPackageIR &ir);
    void ReplayIntoIR(const ir::CompiledPackageIR &new_ir);

    void BeginBatch() noexcept;
    std::vector<std::uint32_t> CommitBatch();

    bool SetScalar(std::uint32_t ir_slot_id, RuntimeValue value);
    bool SetList(std::uint32_t ir_slot_id, ListValue value);
    bool ApplyListDelta(std::uint32_t ir_slot_id, ListDelta delta,
                        std::uint32_t key_field_index = ir::kInvalidIndex);
    bool ApplyJsonPatch(const ir::CompiledPackageIR &ir, std::string_view json_text,
                        std::string *diagnostic = nullptr);

    const RuntimeValue &Scalar(std::uint32_t ir_slot_id) const;
    const ListValue &List(std::uint32_t ir_slot_id) const;

    std::uint64_t Revision() const noexcept
    {
        return revision_;
    }

private:
    void RecordDirty(std::uint32_t ir_slot_id);

    std::vector<std::string> slot_names_;
    std::vector<ir::ValueType> slot_types_;
    std::vector<RuntimeValue> scalars_;
    std::vector<ListValue> lists_;
    std::unordered_map<std::string, RuntimeValue> named_scalars_;
    std::unordered_map<std::string, ListValue> named_lists_;
    std::vector<std::uint32_t> pending_dirty_;
    std::uint32_t batch_depth_{0};
    std::uint64_t revision_{0};
};

class SlotBinder {
public:
    void SetModuleSchema(std::vector<ContractSlotSpec> slots,
                         std::vector<ContractActionSpec> actions);

    SlotBindResult Rebind(const ir::CompiledPackageIR &ir);

    std::uint32_t MapModuleSlot(std::uint32_t local_slot) const noexcept;
    std::uint32_t MapIrAction(std::uint32_t ir_action) const noexcept;

    bool HasModuleSchema() const noexcept
    {
        return !module_slots_.empty() || !module_actions_.empty();
    }

private:
    std::vector<ContractSlotSpec> module_slots_;
    std::vector<ContractActionSpec> module_actions_;
    std::vector<std::uint32_t> module_to_ir_slot_;
    std::vector<std::uint32_t> ir_to_module_action_;
};

class KeyedListReconciler {
public:
    KeyedListDiff Reconcile(std::uint32_t list_id, const ListValue &next_rows,
                            std::span<const std::int64_t> row_keys = {});
    void Reset() noexcept;

private:
    struct CachedList {
        ListValue value;
        std::vector<std::int64_t> keys;
    };

    std::unordered_map<std::uint32_t, CachedList> previous_lists_;
};

class ModelProjectionCache {
public:
    void ResetForIR(const ir::CompiledPackageIR *ir);
    void InvalidateAll() noexcept;
    void InvalidateForSlots(const ir::CompiledPackageIR &ir,
                            std::span<const std::uint32_t> dirty_slots,
                            std::uint64_t state_revision) noexcept;

    const ListValue &QueryRows(const ir::CompiledPackageIR &ir, const StateStore &state,
                               std::uint32_t query_index) const;
    const ListValue &PagerItemRows(const ir::CompiledPackageIR &ir, const StateStore &state,
                                   std::uint32_t pager_index) const;
    const ListValue &PagerPageRows(const ir::CompiledPackageIR &ir, const StateStore &state,
                                   std::uint32_t pager_index) const;
    RuntimeValue EvaluateMetric(const ir::CompiledPackageIR &ir, const StateStore &state,
                                ir::ModelMetricKind kind, std::uint32_t target_index) const;

private:
    struct CachedQuery {
        bool dirty{true};
        ListValue rows;
    };

    struct CachedPager {
        bool dirty{true};
        ListValue items;
        ListValue pages;
        std::size_t total_count{0};
        std::size_t page{0};
        std::size_t page_count{1};
    };

    void EnsureSynced(const StateStore &state) const noexcept;
    const CachedQuery &EnsureQuery(const ir::CompiledPackageIR &ir, const StateStore &state,
                                   std::uint32_t query_index) const;
    const CachedPager &EnsurePager(const ir::CompiledPackageIR &ir, const StateStore &state,
                                   std::uint32_t pager_index) const;

    mutable std::vector<CachedQuery> queries_;
    mutable std::vector<CachedPager> pagers_;
    mutable std::uint64_t synced_revision_{0};
    mutable bool has_synced_revision_{false};
};

struct ExprEvalContext {
    const ir::CompiledPackageIR &ir;
    const StateStore &state;
    const StructRow *item_row{nullptr};
    std::size_t row_index{0};
    std::size_t row_count{0};
    std::span<const LoopEvalFrame> loop_frames{};
    const ModelProjectionCache *models{nullptr};
};

RuntimeValue EvaluateExpr(const ExprEvalContext &ctx, std::uint32_t expr_index);
bool EvaluateBoolExpr(const ExprEvalContext &ctx, std::uint32_t expr_index);
std::string FormatRuntimeValue(const RuntimeValue &value);

class LumenSession {
public:
    LumenSession() = default;

    void RegisterModuleSchema(std::vector<ContractSlotSpec> slots,
                              std::vector<ContractActionSpec> actions);

    SlotBindResult InstallIR(std::shared_ptr<const ir::CompiledPackageIR> ir);
    SlotBindResult HotReloadSource(std::string_view source, std::string_view uri = "<hot-reload>",
                                   const CompileOptions &options = {});
    SlotBindResult HotReloadFile(const std::filesystem::path &entry_path,
                                 const CompileOptions &options = {});

    void BeginStateBatch() noexcept;
    bool SetModuleScalar(std::uint32_t local_slot, RuntimeValue value);
    bool SetModuleList(std::uint32_t local_slot, ListValue value);
    bool PatchModuleList(std::uint32_t local_slot, ListDelta delta);
    bool ApplyJsonStatePatch(std::string_view json_text, std::string *diagnostic = nullptr);
    BatchDelta CommitStateBatch();

    BatchDelta ApplyLocalMutation(std::uint32_t mutation_id);
    std::optional<TypedActionEvent>
    ResolveActionCall(std::uint32_t action_call_id, const StructRow *item_row = nullptr,
                      std::optional<std::string_view> edit_text = std::nullopt) const;
    std::optional<TypedActionEvent>
    ResolveActionCallWithFrames(std::uint32_t action_call_id, std::span<const LoopEvalFrame> frames,
                                std::optional<std::string_view> edit_text = std::nullopt) const;
    std::optional<TypedActionEvent>
    ResolveControlActionCall(std::uint32_t action_call_id, const RuntimeValue &control_value,
                             const StructRow *item_row = nullptr) const;
    std::optional<TypedActionEvent>
    ResolveControlActionCallWithFrames(std::uint32_t action_call_id,
                                       const RuntimeValue &control_value,
                                       std::span<const LoopEvalFrame> frames) const;
    std::optional<TypedActionEvent> ResolveNamedAction(std::string_view action_name,
                                                       std::vector<RuntimeValue> args,
                                                       std::string *diagnostic = nullptr) const;
    const StructRow *FindListRow(std::uint32_t slot_id, std::int64_t key) const noexcept;
    const StructRow *FindListRowForList(std::uint32_t list_idx, std::int64_t key) const noexcept;
    std::vector<LoopEvalFrame>
    ResolveEventLoopFrames(std::uint32_t list_idx, std::uint32_t list_slot, std::int64_t row_key,
                           std::span<const LoopRowLocator> parent_rows) const;

    std::vector<NodePropPatch> EvaluateDirtyPatches(const BatchDelta &delta) const;
    std::optional<std::vector<runtime::NodePatch>>
    EvaluateScenePatches(const BatchDelta &delta) const;

    SemanticSnapshot CaptureSemanticSnapshot() const;
    runtime::Blueprint BuildBlueprint() const;

    const std::shared_ptr<const ir::CompiledPackageIR> &ActiveIR() const noexcept
    {
        return ir_;
    }

    const StateStore &State() const noexcept
    {
        return state_;
    }

    std::uint64_t IrGeneration() const noexcept
    {
        return ir_generation_;
    }

private:
    struct PatchIndex {
        std::vector<std::uint32_t> node_list_owner;
        std::vector<std::vector<std::uint32_t>> list_bindings;
        std::vector<std::uint8_t> node_has_dynamic_subtree;
        std::vector<std::uint8_t> list_has_nested_child_list;
    };

    BatchDelta ComputeDeltaForSlots(std::span<const std::uint32_t> dirty_slots);
    void RebuildPatchIndex();

    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    StateStore state_;
    mutable ModelProjectionCache model_cache_;
    SlotBinder binder_;
    KeyedListReconciler reconciler_;
    PatchIndex patch_index_;
    std::uint64_t ir_generation_{0};
};

std::string FormatSemanticSnapshotJson(const SemanticSnapshot &snapshot);

} // namespace prism::lumen
