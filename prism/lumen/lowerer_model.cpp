#include "lowerer_p.hpp"

#include "prism/compiler/error.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace prism::lumen {

namespace {

constexpr std::string_view kModelItemsName = "items";
constexpr std::string_view kModelPagesName = "pages";
constexpr std::string_view kModelItemVarName = "item";
constexpr std::string_view kPagerPageStructName = "__PagerPage";
constexpr std::string_view kPagerPageIndexField = "index";
constexpr std::string_view kPagerPageActiveField = "active";
constexpr std::string_view kModelSlotPrefix = "models.";

struct MetricLookupEntry {
    std::string_view name;
    ir::ModelMetricKind kind;
    ir::ValueType type;
};

constexpr std::array<MetricLookupEntry, 2> kModelMetrics = {{
    {"count", ir::ModelMetricKind::ModelCount, ir::ValueType::Number},
    {"empty", ir::ModelMetricKind::ModelEmpty, ir::ValueType::Bool},
}};

constexpr std::array<MetricLookupEntry, 2> kQueryMetrics = {{
    {"count", ir::ModelMetricKind::QueryCount, ir::ValueType::Number},
    {"empty", ir::ModelMetricKind::QueryEmpty, ir::ValueType::Bool},
}};

constexpr std::array<MetricLookupEntry, 7> kPagerMetrics = {{
    {"count", ir::ModelMetricKind::PagerCount, ir::ValueType::Number},
    {"total_count", ir::ModelMetricKind::PagerTotalCount, ir::ValueType::Number},
    {"page", ir::ModelMetricKind::PagerPage, ir::ValueType::Number},
    {"page_count", ir::ModelMetricKind::PagerPageCount, ir::ValueType::Number},
    {"has_prev", ir::ModelMetricKind::PagerHasPrev, ir::ValueType::Bool},
    {"has_next", ir::ModelMetricKind::PagerHasNext, ir::ValueType::Bool},
    {"empty", ir::ModelMetricKind::PagerEmpty, ir::ValueType::Bool},
}};

template <std::size_t N>
const MetricLookupEntry *FindMetricEntry(const std::array<MetricLookupEntry, N> &table,
                                         std::string_view name) noexcept
{
    for (const auto &entry : table) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

bool IsReservedModelMember(std::string_view name) noexcept
{
    return name == kModelItemsName || FindMetricEntry(kModelMetrics, name) != nullptr;
}

void AppendUniqueSlot(std::vector<std::uint32_t> &dst, std::uint32_t slot_id)
{
    if (slot_id != ir::kInvalidIndex && std::find(dst.begin(), dst.end(), slot_id) == dst.end()) {
        dst.push_back(slot_id);
    }
}

bool FlattenModelsPath(const Expr &expr, std::vector<std::string_view> &segments)
{
    if (const auto *builtin = std::get_if<BuiltinRootExpr>(&expr.data)) {
        return builtin->root == BuiltinRoot::Models;
    }

    const auto *member = std::get_if<MemberExpr>(&expr.data);
    if (!member) {
        return false;
    }

    if (!FlattenModelsPath(*member->object, segments)) {
        return false;
    }
    segments.push_back(member->member);
    return true;
}

std::optional<std::uint32_t> FindModelQueryIndex(const ir::CompiledPackageIR &ir,
                                                 const ir::ModelDesc &model,
                                                 std::string_view name) noexcept
{
    for (std::uint32_t i = 0; i < model.queries.count; ++i) {
        const std::uint32_t idx = model.queries.offset + i;
        if (ir.String(ir.model_queries[idx].name) == name) {
            return idx;
        }
    }
    return std::nullopt;
}

std::optional<std::uint32_t> FindModelPagerIndex(const ir::CompiledPackageIR &ir,
                                                 const ir::ModelDesc &model,
                                                 std::string_view name) noexcept
{
    for (std::uint32_t i = 0; i < model.pagers.count; ++i) {
        const std::uint32_t idx = model.pagers.offset + i;
        if (ir.String(ir.model_pagers[idx].name) == name) {
            return idx;
        }
    }
    return std::nullopt;
}

} // namespace

void IrLowerer::AppendModelDepRange(std::vector<std::uint32_t> &dst, ir::IndexRange range) const
{
    for (std::uint32_t i = 0; i < range.count; ++i) {
        AppendUniqueSlot(dst, ir_.model_dep_slots[range.offset + i]);
    }
}

std::uint32_t IrLowerer::EnsurePagerPageStruct()
{
    if (pager_page_struct_id_ != ir::kInvalidIndex) {
        return pager_page_struct_id_;
    }

    const std::uint32_t field_offset = static_cast<std::uint32_t>(ir_.struct_fields.size());
    ir_.struct_fields.push_back(
        {InternString(kPagerPageIndexField), ir::ValueType::Number, ir::kInvalidIndex});
    ir_.struct_fields.push_back(
        {InternString(kPagerPageActiveField), ir::ValueType::Bool, ir::kInvalidIndex});

    pager_page_struct_id_ = static_cast<std::uint32_t>(ir_.struct_layouts.size());
    ir_.struct_layouts.push_back({InternString(kPagerPageStructName), {field_offset, 2U}});
    return pager_page_struct_id_;
}

const ModelDecl *IrLowerer::ResolveModelDecl(std::uint32_t app_module_id,
                                             const AppModelBindingAst &binding,
                                             std::uint32_t &out_model_module) const
{
    const auto &syms = module_symbols_[app_module_id];

    if (!binding.target_module.empty()) {
        const auto alias_it = syms.aliases.find(binding.target_module);
        if (alias_it == syms.aliases.end()) {
            return nullptr;
        }
        const std::uint32_t target_mod = alias_it->second;
        const auto &target_syms = module_symbols_[target_mod];
        const auto it = target_syms.models.find(binding.model_name);
        if (it == target_syms.models.end() ||
            (target_mod != app_module_id && !it->second->is_public)) {
            return nullptr;
        }
        out_model_module = target_mod;
        return it->second;
    }

    if (const auto it = syms.models.find(binding.model_name); it != syms.models.end()) {
        out_model_module = app_module_id;
        return it->second;
    }

    if (const auto imp = syms.imported_symbol_module.find(binding.model_name);
        imp != syms.imported_symbol_module.end()) {
        const auto &dep_syms = module_symbols_[imp->second];
        if (const auto it = dep_syms.models.find(binding.model_name);
            it != dep_syms.models.end() && it->second->is_public) {
            out_model_module = imp->second;
            return it->second;
        }
    }

    return nullptr;
}

void IrLowerer::LowerAppModels(std::uint32_t module_id, const AppDecl &app)
{
    for (const auto &binding : app.models) {
        if (model_ids_.contains(binding.alias)) {
            Error(module_id, binding.span, "Duplicate model binding alias '" + binding.alias + "'");
        }

        std::uint32_t model_module = module_id;
        const ModelDecl *decl = ResolveModelDecl(module_id, binding, model_module);
        if (!decl) {
            Error(module_id, binding.span, "Cannot resolve model '" + binding.model_name + "'");
        }

        std::uint32_t item_layout = ir::kInvalidIndex;
        const ir::ValueType items_type =
            ResolveTypeRef(model_module, decl->items_type, item_layout);
        if (items_type != ir::ValueType::List || item_layout >= ir_.struct_layouts.size()) {
            Error(model_module, decl->items_type.span,
                  "Model '" + decl->name + "' items must be a typed list<Struct>");
        }

        const auto &layout = ir_.struct_layouts[item_layout];
        std::uint32_t key_field_idx = ir::kInvalidIndex;
        for (std::uint32_t f = 0; f < layout.fields.count; ++f) {
            const auto &field = ir_.struct_fields[layout.fields.offset + f];
            if (ir_.String(field.name) == decl->key_field) {
                if (field.type != ir::ValueType::String && field.type != ir::ValueType::Number) {
                    Error(model_module, decl->span,
                          "Model key field '" + decl->key_field + "' must be string or number");
                }
                key_field_idx = f;
                break;
            }
        }
        if (key_field_idx == ir::kInvalidIndex) {
            Error(model_module, decl->span,
                  "Model '" + decl->name + "' key field '" + decl->key_field +
                      "' does not exist on struct '" + std::string(ir_.String(layout.name)) + "'");
        }

        const std::string backing_name = std::string(kModelSlotPrefix) + binding.alias;
        const std::uint32_t backing_slot = static_cast<std::uint32_t>(ir_.slots.size());
        ir_.slots.push_back(
            {InternString(backing_name), ir::ValueType::List, item_layout, false, {}});

        const std::uint32_t model_idx = static_cast<std::uint32_t>(ir_.models.size());
        const std::uint32_t query_start = static_cast<std::uint32_t>(ir_.model_queries.size());
        std::unordered_map<std::string, std::uint32_t> local_queries;

        EvalScope query_scope;
        query_scope.module_id = model_module;
        query_scope.allow_global_state = true;
        query_scope.loop_stack.push_back(
            {std::string(kModelItemVarName), {}, {}, item_layout, {backing_slot}});

        for (const auto &qast : decl->queries) {
            if (IsReservedModelMember(qast.name) || local_queries.contains(qast.name)) {
                Error(model_module, qast.span,
                      "Invalid or duplicate query name '" + qast.name + "' in model '" +
                          decl->name + "'");
            }

            std::uint32_t source_query = ir::kInvalidIndex;
            std::vector<std::uint32_t> dep_slots{backing_slot};
            if (qast.source_name != kModelItemsName) {
                const auto sit = local_queries.find(qast.source_name);
                if (sit == local_queries.end()) {
                    Error(model_module, qast.span,
                          "Unknown query source '" + qast.source_name + "' in model '" +
                              decl->name + "'");
                }
                source_query = sit->second;
                AppendModelDepRange(dep_slots, ir_.model_queries[source_query].dep_slots);
            }

            std::uint32_t where_expr = ir::kInvalidIndex;
            if (qast.where_expr) {
                const BoundExpr pred =
                    CompileExpr(*qast.where_expr, query_scope, ir::ValueType::Bool);
                if (pred.type != ir::ValueType::Bool) {
                    Error(model_module, qast.where_expr->span,
                          "Model query 'where' predicate must evaluate to bool");
                }
                for (const std::uint32_t s : pred.touched_slots) {
                    AppendUniqueSlot(dep_slots, s);
                }
                where_expr = MaterializeBoundExpr(pred);
            }

            std::uint32_t order_by_expr = ir::kInvalidIndex;
            if (qast.order_by_expr) {
                const BoundExpr key = CompileExpr(*qast.order_by_expr, query_scope, std::nullopt);
                if (key.type != ir::ValueType::Number && key.type != ir::ValueType::Bool &&
                    key.type != ir::ValueType::String) {
                    Error(model_module, qast.order_by_expr->span,
                          "Model query 'order by' expression must evaluate to number, bool, or "
                          "string");
                }
                for (const std::uint32_t s : key.touched_slots) {
                    AppendUniqueSlot(dep_slots, s);
                }
                order_by_expr = MaterializeBoundExpr(key);
            }

            const std::uint32_t dep_offset = static_cast<std::uint32_t>(ir_.model_dep_slots.size());
            ir_.model_dep_slots.insert(ir_.model_dep_slots.end(), dep_slots.begin(),
                                       dep_slots.end());

            const std::uint32_t qidx = static_cast<std::uint32_t>(ir_.model_queries.size());
            ir_.model_queries.push_back(
                {InternString(qast.name),
                 model_idx,
                 source_query,
                 where_expr,
                 order_by_expr,
                 qast.order_desc,
                 {dep_offset, static_cast<std::uint32_t>(dep_slots.size())}});
            local_queries.emplace(qast.name, qidx);
        }

        const std::uint32_t query_count =
            static_cast<std::uint32_t>(ir_.model_queries.size()) - query_start;
        const std::uint32_t pager_start = static_cast<std::uint32_t>(ir_.model_pagers.size());
        std::unordered_map<std::string, std::uint32_t> local_pagers;

        EvalScope pager_scope;
        pager_scope.module_id = model_module;
        pager_scope.allow_global_state = true;

        for (const auto &past : decl->pagers) {
            if (IsReservedModelMember(past.name) || local_queries.contains(past.name) ||
                local_pagers.contains(past.name)) {
                Error(model_module, past.span,
                      "Invalid or duplicate pager name '" + past.name + "' in model '" +
                          decl->name + "'");
            }

            std::uint32_t source_query = ir::kInvalidIndex;
            std::vector<std::uint32_t> dep_slots{backing_slot};
            if (past.source_name != kModelItemsName) {
                const auto sit = local_queries.find(past.source_name);
                if (sit == local_queries.end()) {
                    Error(model_module, past.span,
                          "Unknown pager source '" + past.source_name + "' in model '" +
                              decl->name + "'");
                }
                source_query = sit->second;
                AppendModelDepRange(dep_slots, ir_.model_queries[source_query].dep_slots);
            }

            const BoundExpr page_val =
                CompileExpr(*past.page_expr, pager_scope, ir::ValueType::Number);
            if (page_val.type != ir::ValueType::Number) {
                Error(model_module, past.page_expr->span, "Pager 'page' must evaluate to number");
            }
            for (const std::uint32_t s : page_val.touched_slots) {
                AppendUniqueSlot(dep_slots, s);
            }

            const BoundExpr size_val =
                CompileExpr(*past.page_size_expr, pager_scope, ir::ValueType::Number);
            if (size_val.type != ir::ValueType::Number) {
                Error(model_module, past.page_size_expr->span,
                      "Pager 'size' must evaluate to number");
            }
            for (const std::uint32_t s : size_val.touched_slots) {
                AppendUniqueSlot(dep_slots, s);
            }

            const std::uint32_t dep_offset = static_cast<std::uint32_t>(ir_.model_dep_slots.size());
            ir_.model_dep_slots.insert(ir_.model_dep_slots.end(), dep_slots.begin(),
                                       dep_slots.end());

            const std::uint32_t pidx = static_cast<std::uint32_t>(ir_.model_pagers.size());
            ir_.model_pagers.push_back(
                {InternString(past.name),
                 model_idx,
                 source_query,
                 MaterializeBoundExpr(page_val),
                 MaterializeBoundExpr(size_val),
                 {dep_offset, static_cast<std::uint32_t>(dep_slots.size())}});
            local_pagers.emplace(past.name, pidx);
            EnsurePagerPageStruct();
        }

        const std::uint32_t pager_count =
            static_cast<std::uint32_t>(ir_.model_pagers.size()) - pager_start;

        ir_.models.push_back({InternString(binding.alias),
                              InternString(decl->name),
                              backing_slot,
                              item_layout,
                              key_field_idx,
                              {query_start, query_count},
                              {pager_start, pager_count}});
        model_ids_.emplace(binding.alias, model_idx);
    }
}

std::optional<ResolvedModelMetric> IrLowerer::TryResolveModelMetric(const MemberExpr &member,
                                                                    const EvalScope &scope,
                                                                    compiler::SourceSpan span) const
{
    std::vector<std::string_view> path;
    if (!FlattenModelsPath(*member.object, path)) {
        return std::nullopt;
    }
    path.push_back(member.member);

    if (!scope.allow_global_state) {
        Error(scope.module_id, span,
              "Immutable components cannot read global 'models'; pass values via props");
    }

    if (path.size() < 2U || path.size() > 3U) {
        Error(scope.module_id, span, "Invalid model metric path");
    }

    const auto mit = model_ids_.find(std::string(path[0]));
    if (mit == model_ids_.end()) {
        Error(scope.module_id, span, "Unknown model binding '" + std::string(path[0]) + "'");
    }

    const std::uint32_t model_idx = mit->second;
    const auto &model = ir_.models[model_idx];

    if (path.size() == 2U) {
        const auto *entry = FindMetricEntry(kModelMetrics, path[1]);
        if (!entry) {
            Error(scope.module_id, span,
                  "Unknown metric '." + std::string(path[1]) + "' on model '" +
                      std::string(path[0]) + "'");
        }
        return ResolvedModelMetric{entry->kind, model_idx, entry->type, {model.backing_slot_id}};
    }

    if (const auto qidx = FindModelQueryIndex(ir_, model, path[1])) {
        const auto *entry = FindMetricEntry(kQueryMetrics, path[2]);
        if (!entry) {
            Error(scope.module_id, span,
                  "Unknown query metric '." + std::string(path[2]) + "' on query '" +
                      std::string(path[1]) + "'");
        }
        std::vector<std::uint32_t> deps;
        AppendModelDepRange(deps, ir_.model_queries[*qidx].dep_slots);
        return ResolvedModelMetric{entry->kind, *qidx, entry->type, std::move(deps)};
    }

    if (const auto pidx = FindModelPagerIndex(ir_, model, path[1])) {
        const auto *entry = FindMetricEntry(kPagerMetrics, path[2]);
        if (!entry) {
            Error(scope.module_id, span,
                  "Unknown pager metric '." + std::string(path[2]) + "' on pager '" +
                      std::string(path[1]) + "'");
        }
        std::vector<std::uint32_t> deps;
        AppendModelDepRange(deps, ir_.model_pagers[*pidx].dep_slots);
        return ResolvedModelMetric{entry->kind, *pidx, entry->type, std::move(deps)};
    }

    Error(scope.module_id, span,
          "Unknown query or pager '" + std::string(path[1]) + "' on model '" +
              std::string(path[0]) + "'");
}

ResolvedForSource IrLowerer::ResolveForLoopSource(const Expr &list_expr, const EvalScope &scope,
                                                  compiler::SourceSpan span)
{
    std::vector<std::string_view> model_path;
    if (FlattenModelsPath(list_expr, model_path)) {
        if (!scope.allow_global_state) {
            Error(scope.module_id, span,
                  "Immutable components cannot iterate global 'models' directly");
        }
        if (model_path.empty() || model_path.size() > 3U) {
            Error(scope.module_id, span, "Invalid model list reference in 'for' loop");
        }

        const auto mit = model_ids_.find(std::string(model_path[0]));
        if (mit == model_ids_.end()) {
            Error(scope.module_id, span,
                  "Unknown model binding '" + std::string(model_path[0]) + "'");
        }
        const std::uint32_t model_idx = mit->second;
        const auto &model = ir_.models[model_idx];

        if (model_path.size() == 1U ||
            (model_path.size() == 2U && model_path[1] == kModelItemsName)) {
            return {ir::ListSourceKind::ModelItems, model.backing_slot_id,  model_idx, 0U,
                    model.item_struct_layout,       {model.backing_slot_id}};
        }

        if (model_path.size() == 2U) {
            if (const auto qidx = FindModelQueryIndex(ir_, model, model_path[1])) {
                std::vector<std::uint32_t> deps;
                AppendModelDepRange(deps, ir_.model_queries[*qidx].dep_slots);
                return {ir::ListSourceKind::ModelQuery, model.backing_slot_id, *qidx, 0U,
                        model.item_struct_layout,       std::move(deps)};
            }
            if (const auto pidx = FindModelPagerIndex(ir_, model, model_path[1])) {
                std::vector<std::uint32_t> deps;
                AppendModelDepRange(deps, ir_.model_pagers[*pidx].dep_slots);
                return {ir::ListSourceKind::ModelPagerItems,
                        model.backing_slot_id,
                        *pidx,
                        0U,
                        model.item_struct_layout,
                        std::move(deps)};
            }
            Error(scope.module_id, span,
                  "Unknown model query or pager '" + std::string(model_path[1]) + "'");
        }

        const auto pidx = FindModelPagerIndex(ir_, model, model_path[1]);
        if (!pidx) {
            Error(scope.module_id, span,
                  "Only model pagers support '." + std::string(model_path[2]) + "' sub-lists");
        }

        std::vector<std::uint32_t> deps;
        AppendModelDepRange(deps, ir_.model_pagers[*pidx].dep_slots);
        if (model_path[2] == kModelItemsName) {
            return {ir::ListSourceKind::ModelPagerItems,
                    model.backing_slot_id,
                    *pidx,
                    0U,
                    model.item_struct_layout,
                    std::move(deps)};
        }
        if (model_path[2] == kModelPagesName) {
            return {ir::ListSourceKind::ModelPagerPages,
                    model.backing_slot_id,
                    *pidx,
                    0U,
                    EnsurePagerPageStruct(),
                    std::move(deps)};
        }

        Error(scope.module_id, span,
              "Unknown pager list projection '." + std::string(model_path[2]) +
                  "'; expected '.items' or '.pages'");
    }

    const auto *member = std::get_if<MemberExpr>(&list_expr.data);
    if (!member) {
        Error(scope.module_id, span,
              "'for' loop source must be 'state.<list>', 'models.<model>...', or "
              "'<item>.<list_field>'");
    }

    if (const auto *root_builtin = std::get_if<BuiltinRootExpr>(&member->object->data)) {
        if (root_builtin->root == BuiltinRoot::State) {
            if (!scope.allow_global_state) {
                Error(scope.module_id, span,
                      "Immutable components cannot iterate global 'state' directly");
            }
            const auto slot_it = slot_ids_.find(member->member);
            if (slot_it == slot_ids_.end()) {
                Error(scope.module_id, span, "Unknown state list '" + member->member + "'");
            }
            const std::uint32_t source_slot = slot_it->second;
            const auto &slot_desc = ir_.slots[source_slot];
            if (slot_desc.type != ir::ValueType::List ||
                slot_desc.struct_layout == ir::kInvalidIndex) {
                Error(scope.module_id, span,
                      "State slot '" + member->member + "' is not a typed list");
            }
            return {ir::ListSourceKind::SlotList, source_slot,  ir::kInvalidIndex, 0U,
                    slot_desc.struct_layout,      {source_slot}};
        }
    }

    if (const auto *ident = std::get_if<IdentExpr>(&member->object->data)) {
        std::uint32_t parent_layout = ir::kInvalidIndex;
        std::uint32_t parent_depth = 0U;
        std::vector<std::uint32_t> parent_deps;
        bool found_parent = false;

        for (std::size_t idx = scope.loop_stack.size(); idx > 0U; --idx) {
            const auto &frame = scope.loop_stack[idx - 1U];
            if (!frame.item_var.empty() && frame.item_var == ident->name) {
                parent_layout = frame.struct_layout;
                parent_depth = static_cast<std::uint32_t>(scope.loop_stack.size() - idx);
                parent_deps = frame.dep_slots;
                found_parent = true;
                break;
            }
        }

        if (!found_parent) {
            if (const auto pit = scope.params.find(ident->name);
                pit != scope.params.end() && pit->second.type == ir::ValueType::Struct) {
                parent_layout = pit->second.static_value.u32_a;
                const std::uint32_t frame_idx = pit->second.static_value.u32_b;
                if (frame_idx < scope.loop_stack.size()) {
                    parent_depth =
                        static_cast<std::uint32_t>((scope.loop_stack.size() - 1U) - frame_idx);
                    parent_deps = pit->second.touched_slots;
                    found_parent = true;
                }
            }
        }

        if (found_parent && parent_layout < ir_.struct_layouts.size()) {
            const auto &layout = ir_.struct_layouts[parent_layout];
            for (std::uint32_t f = 0; f < layout.fields.count; ++f) {
                const auto &field = ir_.struct_fields[layout.fields.offset + f];
                if (ir_.String(field.name) == member->member) {
                    if (field.type != ir::ValueType::List ||
                        field.nested_struct >= ir_.struct_layouts.size()) {
                        Error(scope.module_id, span,
                              "Struct field '" + member->member + "' is not a typed list<Struct>");
                    }
                    const std::uint32_t primary_slot =
                        parent_deps.empty() ? ir::kInvalidIndex : parent_deps.front();
                    return {ir::ListSourceKind::NestedField,
                            primary_slot,
                            f,
                            parent_depth,
                            field.nested_struct,
                            std::move(parent_deps)};
                }
            }
            Error(scope.module_id, span,
                  "Struct '" + std::string(ir_.String(layout.name)) + "' has no list field '" +
                      member->member + "'");
        }
    }

    Error(scope.module_id, span,
          "'for' loop source must be 'state.<list>', 'models.<model>...', or "
          "'<item>.<list_field>'");
}

} // namespace prism::lumen
