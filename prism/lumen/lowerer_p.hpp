#pragma once

#include "catalog_p.hpp"
#include "module_loader_p.hpp"

#include "prism/contracts/gradient.hpp"
#include "prism/ir/compiled_package_ir.hpp"
#include "prism/lumen/ast.hpp"
#include "prism/lumen/compiler.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::lumen {

inline constexpr std::string_view kLayoutMotionTarget = "layout";

struct BoundExpr {
    bool is_static{false};
    ir::ValueType type{ir::ValueType::Void};
    ir::ScalarValue static_value{};
    std::uint32_t expr_index{ir::kInvalidIndex};
    bool uses_theme_token{false};
    bool uses_item_field{false};
    std::vector<std::uint32_t> touched_slots;
};

struct LoopScopeFrame {
    std::string item_var;
    std::string index_var;
    std::string count_var;
    std::uint32_t struct_layout{ir::kInvalidIndex};
    std::vector<std::uint32_t> dep_slots;
};

struct EvalScope {
    std::uint32_t module_id{0};
    bool allow_global_state{true};
    std::vector<LoopScopeFrame> loop_stack;
    std::unordered_map<std::string, BoundExpr> params;

    bool HasLoopScalarVar(std::string_view name) const noexcept
    {
        for (const auto &frame : loop_stack) {
            if ((!frame.index_var.empty() && frame.index_var == name) ||
                (!frame.count_var.empty() && frame.count_var == name)) {
                return true;
            }
        }
        return false;
    }
};

struct ResolvedModelMetric {
    ir::ModelMetricKind kind{ir::ModelMetricKind::ModelCount};
    std::uint32_t target_index{ir::kInvalidIndex};
    ir::ValueType value_type{ir::ValueType::Number};
    std::vector<std::uint32_t> dep_slots;
};

struct ResolvedForSource {
    ir::ListSourceKind kind{ir::ListSourceKind::SlotList};
    std::uint32_t source_slot{ir::kInvalidIndex};
    std::uint32_t source_index{ir::kInvalidIndex};
    std::uint32_t nested_parent_depth{0};
    std::uint32_t item_struct_layout{ir::kInvalidIndex};
    std::vector<std::uint32_t> dep_slots;
};

struct SymbolRef {
    std::uint32_t module_id{0};
    std::uint32_t decl_index{0};
};

class IrLowerer {
public:
    IrLowerer(const ModuleDag &dag, const CompileOptions &options);

    ir::CompiledPackageIR Lower();

    ir::StringSlice InternString(std::string_view text);
    std::uint32_t InternGradient(const contracts::GradientTemplate &tmpl);
    std::uint32_t RegisterAsset(std::string_view path, const compiler::SourceOrigin &origin,
                                compiler::SourceSpan span);

    BoundExpr CompileExpr(const Expr &expr, const EvalScope &scope,
                          std::optional<ir::ValueType> expected_type = std::nullopt,
                          EnumDomain enum_domain = EnumDomain::None);

    const LoadedModule &Module(std::uint32_t id) const;
    [[noreturn]] void Error(std::uint32_t module_id, compiler::SourceSpan span,
                            std::string message) const;

    const std::unordered_map<std::string, std::uint32_t> &StructIds() const noexcept
    {
        return struct_ids_;
    }

    const std::unordered_map<std::string, std::uint32_t> &SlotIds() const noexcept
    {
        return slot_ids_;
    }

    const std::unordered_map<std::string, std::uint32_t> &ActionIds() const noexcept
    {
        return action_ids_;
    }

    const std::unordered_map<std::string, std::uint32_t> &PresetIds() const noexcept
    {
        return preset_ids_;
    }

    const std::unordered_map<std::string, BoundExpr> &Consts() const noexcept
    {
        return const_values_;
    }

    ir::CompiledPackageIR &Ir() noexcept
    {
        return ir_;
    }

    const ir::CompiledPackageIR &Ir() const noexcept
    {
        return ir_;
    }

    const CompileOptions &Options() const noexcept
    {
        return options_;
    }

    std::uint32_t MaterializeBoundExpr(const BoundExpr &expr);
    std::uint32_t RegisterActionCall(const CallExpr &call, const EvalScope &scope,
                                     compiler::SourceSpan span);
    std::uint32_t RegisterLocalMutation(const LocalMutationExpr &mutation, const EvalScope &scope,
                                        compiler::SourceSpan span);
    void RegisterRefSlot(std::uint32_t ref_key_slot, std::uint32_t module_id, std::string ref_name,
                         compiler::SourceSpan span);

    std::optional<ResolvedModelMetric> TryResolveModelMetric(const MemberExpr &member,
                                                             const EvalScope &scope,
                                                             compiler::SourceSpan span) const;
    ResolvedForSource ResolveForLoopSource(const Expr &list_expr, const EvalScope &scope,
                                           compiler::SourceSpan span);

private:
    struct PendingDep {
        std::uint32_t slot_id{ir::kInvalidIndex};
        std::uint32_t template_node{ir::kInvalidIndex};
        std::uint32_t binding_index{ir::kInvalidIndex};
        ir::ImpactFlags impact{ir::ImpactFlags::FullLayout};
    };

    struct PendingRefResolution {
        std::uint32_t ref_key_slot{0};
        std::uint32_t module_id{0};
        std::string ref_name;
        compiler::SourceSpan span{};
    };

    void BeginViewRefScope();
    void FinalizeViewRefScope();

    void IndexModuleDeclarations();
    void RegisterStruct(std::uint32_t module_id, const StructDecl &decl);
    void RegisterConst(std::uint32_t module_id, const ConstDecl &decl);
    void RegisterPreset(std::uint32_t module_id, const PresetDecl &decl);
    ir::LifecyclePoseDesc
    CompileLifecyclePose(std::uint32_t module_id, const LifecyclePoseAst &pose,
                         const EvalScope &scope, std::vector<ir::PropAssign> &prop_pool,
                         const ir::LifecyclePoseDesc *base = nullptr,
                         const std::vector<ir::PropAssign> *base_pool = nullptr);
    void LowerApp(std::uint32_t module_id, const AppDecl &app);
    void LowerPreview(std::uint32_t module_id, const PreviewDecl &preview);

    ir::ValueType ResolveTypeRef(std::uint32_t module_id, const TypeRef &type_ref,
                                 std::uint32_t &out_struct_layout) const;
    const ComponentDecl *ResolveComponent(std::uint32_t module_id, std::string_view name,
                                          std::uint32_t &out_owner_module) const;
    const BehaviorDecl *ResolveBehavior(std::uint32_t module_id, std::string_view name,
                                        std::uint32_t &out_owner_module) const;
    void LowerAttachedBehaviors(std::uint32_t node_id, const ElementNode &elem,
                                const ControlDescriptor &ctrl, const EvalScope &scope);
    std::optional<std::uint32_t> ResolvePresetId(std::uint32_t module_id,
                                                 std::string_view name) const;
    const ViewDecl *ResolveRegionView(std::uint32_t app_module_id, const RegionDeclAst &region,
                                      std::uint32_t &out_view_module) const;
    const ModelDecl *ResolveModelDecl(std::uint32_t app_module_id,
                                      const AppModelBindingAst &binding,
                                      std::uint32_t &out_model_module) const;
    void LowerAppModels(std::uint32_t module_id, const AppDecl &app);
    std::uint32_t EnsurePagerPageStruct();
    void AppendModelDepRange(std::vector<std::uint32_t> &dst, ir::IndexRange range) const;

    std::uint32_t AllocateNode(ir::ControlKind kind, std::uint32_t parent);
    std::uint32_t LowerUiNode(const UiNode &node, std::uint32_t parent, const EvalScope &scope,
                              std::size_t call_depth);
    std::uint32_t LowerElement(const ElementNode &elem, compiler::SourceSpan span,
                               std::uint32_t parent, const EvalScope &scope,
                               std::size_t call_depth);
    std::uint32_t LowerComponentInvocation(const ComponentDecl &comp, std::uint32_t comp_module,
                                           const ElementNode &call_site, compiler::SourceSpan span,
                                           std::uint32_t parent, const EvalScope &caller_scope,
                                           std::size_t call_depth);
    std::uint32_t LowerConditional(const ConditionalNode &cond, compiler::SourceSpan span,
                                   std::uint32_t parent, const EvalScope &scope,
                                   std::size_t call_depth);
    std::uint32_t LowerForLoop(const ForLoopNode &loop, compiler::SourceSpan span,
                               std::uint32_t parent, const EvalScope &scope,
                               std::size_t call_depth);

    void RunPostLoweringPasses();
    void ComputeNodePurityAndFlags();
    void BuildChunks();
    void BuildSlotDependencyTable();
    void BuildSemanticProjection();

    const ModuleDag &dag_;
    const CompileOptions &options_;
    ir::CompiledPackageIR ir_;

    std::unordered_map<std::string, ir::StringSlice> interned_strings_;
    std::unordered_map<std::string, std::uint32_t> asset_ids_;
    std::unordered_map<std::string, std::uint32_t> struct_ids_;
    std::unordered_map<std::string, std::uint32_t> slot_ids_;
    std::unordered_map<std::string, std::uint32_t> action_ids_;
    std::unordered_map<std::string, std::uint32_t> preset_ids_;
    std::unordered_map<std::string, std::uint32_t> region_ids_;
    std::unordered_map<std::string, std::uint32_t> model_ids_;
    std::unordered_map<std::string, BoundExpr> const_values_;
    std::uint32_t pager_page_struct_id_{ir::kInvalidIndex};

    struct ModuleSymbols {
        std::unordered_map<std::string, const ComponentDecl *> components;
        std::unordered_map<std::string, const BehaviorDecl *> behaviors;
        std::unordered_map<std::string, const ViewDecl *> views;
        std::unordered_map<std::string, const ModelDecl *> models;
        std::unordered_map<std::string, std::uint32_t> presets;
        std::unordered_map<std::string, std::uint32_t> aliases;
        std::unordered_map<std::string, std::uint32_t> imported_symbol_module;
    };

    std::vector<ModuleSymbols> module_symbols_;
    std::vector<bool> node_uses_theme_;
    std::vector<PendingDep> pending_deps_;
    std::unordered_map<std::string, std::uint32_t> view_refs_;
    std::vector<PendingRefResolution> pending_refs_;
};

} // namespace prism::lumen
