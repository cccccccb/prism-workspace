#include "runtime_blueprint_p.hpp"

#include "prism/lumen/runtime.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <string>
#include <variant>
#include <vector>

namespace prism::lumen {

namespace {

const ListValue &EmptyListValue() noexcept
{
    static const ListValue kEmpty{};
    return kEmpty;
}

bool RangeIntersectsSlots(const ir::CompiledPackageIR &ir, ir::IndexRange range,
                          std::span<const std::uint32_t> dirty_slots) noexcept
{
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const std::uint32_t idx = range.offset + i;
        if (idx >= ir.model_dep_slots.size()) {
            continue;
        }
        const std::uint32_t dep = ir.model_dep_slots[idx];
        if (std::find(dirty_slots.begin(), dirty_slots.end(), dep) != dirty_slots.end()) {
            return true;
        }
    }
    return false;
}

bool OrderValueLess(const RuntimeValue &lhs, const RuntimeValue &rhs) noexcept
{
    if (const auto *la = std::get_if<bool>(&lhs)) {
        if (const auto *rb = std::get_if<bool>(&rhs)) {
            return static_cast<int>(*la) < static_cast<int>(*rb);
        }
    }
    if (const auto *la = std::get_if<double>(&lhs)) {
        if (const auto *rb = std::get_if<double>(&rhs)) {
            const bool a_nan = std::isnan(*la);
            const bool b_nan = std::isnan(*rb);
            if (a_nan || b_nan) {
                return !a_nan && b_nan;
            }
            return *la < *rb;
        }
    }
    if (const auto *la = std::get_if<std::string>(&lhs)) {
        if (const auto *rb = std::get_if<std::string>(&rhs)) {
            return *la < *rb;
        }
    }
    return false;
}

struct SortKeyComparator {
    const std::vector<RuntimeValue> *keys{nullptr};
    bool descending{false};

    bool operator()(std::size_t lhs_idx, std::size_t rhs_idx) const noexcept
    {
        const auto &a = (*keys)[lhs_idx];
        const auto &b = (*keys)[rhs_idx];
        return descending ? OrderValueLess(b, a) : OrderValueLess(a, b);
    }
};

double SafeNumber(const RuntimeValue &val, double fallback) noexcept
{
    if (const auto *n = std::get_if<double>(&val); n && std::isfinite(*n)) {
        return *n;
    }
    return fallback;
}

} // namespace

void ModelProjectionCache::ResetForIR(const ir::CompiledPackageIR *ir)
{
    queries_.clear();
    pagers_.clear();
    has_synced_revision_ = false;
    synced_revision_ = 0U;

    if (!ir) {
        return;
    }

    queries_.resize(ir->model_queries.size());
    pagers_.resize(ir->model_pagers.size());
}

void ModelProjectionCache::InvalidateAll() noexcept
{
    for (auto &q : queries_) {
        q.dirty = true;
    }
    for (auto &p : pagers_) {
        p.dirty = true;
    }
}

void ModelProjectionCache::InvalidateForSlots(const ir::CompiledPackageIR &ir,
                                              std::span<const std::uint32_t> dirty_slots,
                                              std::uint64_t state_revision) noexcept
{
    if (queries_.size() != ir.model_queries.size() || pagers_.size() != ir.model_pagers.size()) {
        ResetForIR(&ir);
        synced_revision_ = state_revision;
        has_synced_revision_ = true;
        return;
    }

    if (!has_synced_revision_) {
        InvalidateAll();
        synced_revision_ = state_revision;
        has_synced_revision_ = true;
        return;
    }

    for (std::size_t i = 0; i < ir.model_queries.size(); ++i) {
        if (RangeIntersectsSlots(ir, ir.model_queries[i].dep_slots, dirty_slots)) {
            queries_[i].dirty = true;
        }
    }
    for (std::size_t i = 0; i < ir.model_pagers.size(); ++i) {
        if (RangeIntersectsSlots(ir, ir.model_pagers[i].dep_slots, dirty_slots)) {
            pagers_[i].dirty = true;
        }
    }

    synced_revision_ = state_revision;
    has_synced_revision_ = true;
}

void ModelProjectionCache::EnsureSynced(const StateStore &state) const noexcept
{
    const std::uint64_t rev = state.Revision();
    if (!has_synced_revision_ || synced_revision_ != rev) {
        for (auto &q : queries_) {
            q.dirty = true;
        }
        for (auto &p : pagers_) {
            p.dirty = true;
        }
        synced_revision_ = rev;
        has_synced_revision_ = true;
    }
}

const ModelProjectionCache::CachedQuery &
ModelProjectionCache::EnsureQuery(const ir::CompiledPackageIR &ir, const StateStore &state,
                                  std::uint32_t query_index) const
{
    static const CachedQuery kEmpty{};
    if (query_index >= ir.model_queries.size()) {
        return kEmpty;
    }
    if (queries_.size() != ir.model_queries.size()) {
        queries_.assign(ir.model_queries.size(), CachedQuery{});
    }
    EnsureSynced(state);

    auto &entry = queries_[query_index];
    if (!entry.dirty) {
        return entry;
    }

    const auto &desc = ir.model_queries[query_index];
    const ListValue &source = desc.source_query != ir::kInvalidIndex
                                  ? EnsureQuery(ir, state, desc.source_query).rows
                                  : (desc.model_index < ir.models.size()
                                         ? state.List(ir.models[desc.model_index].backing_slot_id)
                                         : EmptyListValue());

    std::vector<std::size_t> selected;
    selected.reserve(source.rows.size());

    const std::size_t src_count = source.rows.size();
    for (std::size_t i = 0; i < src_count; ++i) {
        const StructRow &row = source.rows[i];
        if (desc.where_expr != ir::kInvalidIndex) {
            const LoopEvalFrame frame{&row, i, src_count};
            const ExprEvalContext ctx{ir, state, &row, i, src_count, {&frame, 1U}, this};
            if (!EvaluateBoolExpr(ctx, desc.where_expr)) {
                continue;
            }
        }
        selected.push_back(i);
    }

    if (desc.order_by_expr != ir::kInvalidIndex && selected.size() > 1U) {
        std::vector<RuntimeValue> sort_keys;
        sort_keys.reserve(selected.size());
        const std::size_t sel_count = selected.size();
        for (std::size_t pos = 0; pos < sel_count; ++pos) {
            const StructRow &row = source.rows[selected[pos]];
            const LoopEvalFrame frame{&row, pos, sel_count};
            const ExprEvalContext ctx{ir, state, &row, pos, sel_count, {&frame, 1U}, this};
            sort_keys.push_back(EvaluateExpr(ctx, desc.order_by_expr));
        }

        std::vector<std::size_t> order(sel_count);
        std::iota(order.begin(), order.end(), 0U);
        std::stable_sort(order.begin(), order.end(),
                         SortKeyComparator{&sort_keys, desc.order_desc});

        entry.rows.rows.clear();
        entry.rows.rows.reserve(sel_count);
        for (const std::size_t ord : order) {
            entry.rows.rows.push_back(source.rows[selected[ord]]);
        }
    } else {
        entry.rows.rows.clear();
        entry.rows.rows.reserve(selected.size());
        for (const std::size_t idx : selected) {
            entry.rows.rows.push_back(source.rows[idx]);
        }
    }

    entry.dirty = false;
    return entry;
}

const ModelProjectionCache::CachedPager &
ModelProjectionCache::EnsurePager(const ir::CompiledPackageIR &ir, const StateStore &state,
                                  std::uint32_t pager_index) const
{
    static const CachedPager kEmpty{};
    if (pager_index >= ir.model_pagers.size()) {
        return kEmpty;
    }
    if (pagers_.size() != ir.model_pagers.size()) {
        pagers_.assign(ir.model_pagers.size(), CachedPager{});
    }
    EnsureSynced(state);

    auto &entry = pagers_[pager_index];
    if (!entry.dirty) {
        return entry;
    }

    const auto &desc = ir.model_pagers[pager_index];
    const ListValue &source = desc.source_query != ir::kInvalidIndex
                                  ? EnsureQuery(ir, state, desc.source_query).rows
                                  : (desc.model_index < ir.models.size()
                                         ? state.List(ir.models[desc.model_index].backing_slot_id)
                                         : EmptyListValue());

    const ExprEvalContext ctx{ir, state, nullptr, 0U, 0U, {}, this};
    const double raw_size = std::floor(SafeNumber(EvaluateExpr(ctx, desc.page_size_expr), 1.0));
    const std::size_t page_size =
        raw_size >= 1.0 ? static_cast<std::size_t>(std::min(raw_size, 1024.0)) : 1U;

    const std::size_t total = source.rows.size();
    const std::size_t page_count = total == 0U ? 1U : ((total + page_size - 1U) / page_size);

    const double raw_page = std::floor(SafeNumber(EvaluateExpr(ctx, desc.page_expr), 0.0));
    const std::size_t clamped_page =
        raw_page <= 0.0
            ? 0U
            : std::min<std::size_t>(static_cast<std::size_t>(raw_page), page_count - 1U);

    const std::size_t start = std::min(clamped_page * page_size, total);
    const std::size_t end = std::min(start + page_size, total);

    entry.total_count = total;
    entry.page = clamped_page;
    entry.page_count = page_count;

    entry.items.rows.clear();
    entry.items.rows.reserve(end - start);
    for (std::size_t i = start; i < end; ++i) {
        entry.items.rows.push_back(source.rows[i]);
    }

    entry.pages.rows.clear();
    entry.pages.rows.reserve(page_count);
    for (std::size_t p = 0; p < page_count; ++p) {
        StructRow dot;
        dot.key = static_cast<std::int64_t>(p);
        dot.fields = {static_cast<double>(p), p == clamped_page};
        entry.pages.rows.push_back(std::move(dot));
    }

    entry.dirty = false;
    return entry;
}

const ListValue &ModelProjectionCache::QueryRows(const ir::CompiledPackageIR &ir,
                                                 const StateStore &state,
                                                 std::uint32_t query_index) const
{
    return EnsureQuery(ir, state, query_index).rows;
}

const ListValue &ModelProjectionCache::PagerItemRows(const ir::CompiledPackageIR &ir,
                                                     const StateStore &state,
                                                     std::uint32_t pager_index) const
{
    return EnsurePager(ir, state, pager_index).items;
}

const ListValue &ModelProjectionCache::PagerPageRows(const ir::CompiledPackageIR &ir,
                                                     const StateStore &state,
                                                     std::uint32_t pager_index) const
{
    return EnsurePager(ir, state, pager_index).pages;
}

RuntimeValue ModelProjectionCache::EvaluateMetric(const ir::CompiledPackageIR &ir,
                                                  const StateStore &state, ir::ModelMetricKind kind,
                                                  std::uint32_t target_index) const
{
    switch (kind) {
    case ir::ModelMetricKind::ModelCount: {
        if (target_index >= ir.models.size()) {
            return 0.0;
        }
        return static_cast<double>(state.List(ir.models[target_index].backing_slot_id).rows.size());
    }
    case ir::ModelMetricKind::ModelEmpty: {
        if (target_index >= ir.models.size()) {
            return true;
        }
        return state.List(ir.models[target_index].backing_slot_id).rows.empty();
    }
    case ir::ModelMetricKind::QueryCount:
        return static_cast<double>(EnsureQuery(ir, state, target_index).rows.rows.size());
    case ir::ModelMetricKind::QueryEmpty:
        return EnsureQuery(ir, state, target_index).rows.rows.empty();
    case ir::ModelMetricKind::PagerCount:
        return static_cast<double>(EnsurePager(ir, state, target_index).items.rows.size());
    case ir::ModelMetricKind::PagerTotalCount:
        return static_cast<double>(EnsurePager(ir, state, target_index).total_count);
    case ir::ModelMetricKind::PagerPage:
        return static_cast<double>(EnsurePager(ir, state, target_index).page);
    case ir::ModelMetricKind::PagerPageCount:
        return static_cast<double>(EnsurePager(ir, state, target_index).page_count);
    case ir::ModelMetricKind::PagerHasPrev:
        return EnsurePager(ir, state, target_index).page > 0U;
    case ir::ModelMetricKind::PagerHasNext: {
        const auto &p = EnsurePager(ir, state, target_index);
        return (p.page + 1U) < p.page_count;
    }
    case ir::ModelMetricKind::PagerEmpty:
        return EnsurePager(ir, state, target_index).items.rows.empty();
    case ir::ModelMetricKind::Count:
        break;
    }
    return {};
}

namespace detail {

static void MixFnv64(std::uint64_t &h, std::uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ULL;
}

std::uint64_t MakeNestedNodeSourceKey(std::uint32_t template_node,
                                      std::span<const LoopRowLocator> row_path,
                                      std::uint32_t innermost_list_slot) noexcept
{
    if (row_path.empty()) {
        return MakeNodeSourceKey(template_node, false, 0U, 0);
    }
    if (row_path.size() == 1U) {
        return MakeNodeSourceKey(template_node, true, innermost_list_slot, row_path[0].row_key);
    }

    std::uint64_t h = 14695981039346656037ULL;
    MixFnv64(h, static_cast<std::uint64_t>(template_node) + 1ULL);
    MixFnv64(h, static_cast<std::uint64_t>(innermost_list_slot) + 0x9E3779B9ULL);
    for (const auto &loc : row_path) {
        MixFnv64(h, static_cast<std::uint64_t>(loc.list_index) + 0x517CC1B7ULL);
        MixFnv64(h, static_cast<std::uint64_t>(loc.row_key));
    }
    return h == 0ULL ? 1ULL : h;
}

const ListValue *ResolveListRows(const ir::CompiledPackageIR &ir, const StateStore &state,
                                 const ModelProjectionCache *models,
                                 const ir::KeyedListDesc &list_desc,
                                 std::span<const LoopEvalFrame> outer_frames) noexcept
{
    switch (list_desc.source_kind) {
    case ir::ListSourceKind::SlotList:
        return &state.List(list_desc.source_slot);
    case ir::ListSourceKind::ModelItems:
        if (list_desc.source_index < ir.models.size()) {
            return &state.List(ir.models[list_desc.source_index].backing_slot_id);
        }
        return &EmptyListValue();
    case ir::ListSourceKind::ModelQuery:
        if (models) {
            return &models->QueryRows(ir, state, list_desc.source_index);
        }
        return &EmptyListValue();
    case ir::ListSourceKind::ModelPagerItems:
        if (models) {
            return &models->PagerItemRows(ir, state, list_desc.source_index);
        }
        return &EmptyListValue();
    case ir::ListSourceKind::ModelPagerPages:
        if (models) {
            return &models->PagerPageRows(ir, state, list_desc.source_index);
        }
        return &EmptyListValue();
    case ir::ListSourceKind::NestedField: {
        if (outer_frames.empty() || list_desc.nested_parent_depth >= outer_frames.size()) {
            return &EmptyListValue();
        }
        const StructRow *parent_row =
            outer_frames[outer_frames.size() - 1U - list_desc.nested_parent_depth].row;
        if (!parent_row || list_desc.source_index >= parent_row->fields.size()) {
            return &EmptyListValue();
        }
        if (const auto *nested =
                std::get_if<NestedListValue>(&parent_row->fields[list_desc.source_index]);
            nested && nested->value) {
            return nested->value.get();
        }
        return &EmptyListValue();
    }
    }
    return &EmptyListValue();
}

} // namespace detail

} // namespace prism::lumen
