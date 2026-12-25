#include "pir_codec_p.hpp"

#include <stdexcept>

namespace prism::ir::detail {

namespace {

bool RangeInBounds(IndexRange range, std::size_t total) noexcept
{
    return range.offset <= total && range.count <= total - range.offset;
}

void WriteModelQuery(BinaryWriter &out, const ModelQueryDesc &q)
{
    out.WriteSlice(q.name);
    out.WriteU32(q.model_index);
    out.WriteU32(q.source_query);
    out.WriteU32(q.where_expr);
    out.WriteU32(q.order_by_expr);
    out.WriteU8(q.order_desc ? 1U : 0U);
    out.WriteRange(q.dep_slots);
}

ModelQueryDesc ReadModelQuery(BinaryReader &in)
{
    ModelQueryDesc q;
    q.name = in.ReadSlice();
    q.model_index = in.ReadU32();
    q.source_query = in.ReadU32();
    q.where_expr = in.ReadU32();
    q.order_by_expr = in.ReadU32();
    q.order_desc = in.ReadU8() != 0U;
    q.dep_slots = in.ReadRange();
    return q;
}

void WriteModelPager(BinaryWriter &out, const ModelPagerDesc &p)
{
    out.WriteSlice(p.name);
    out.WriteU32(p.model_index);
    out.WriteU32(p.source_query);
    out.WriteU32(p.page_expr);
    out.WriteU32(p.page_size_expr);
    out.WriteRange(p.dep_slots);
}

ModelPagerDesc ReadModelPager(BinaryReader &in)
{
    ModelPagerDesc p;
    p.name = in.ReadSlice();
    p.model_index = in.ReadU32();
    p.source_query = in.ReadU32();
    p.page_expr = in.ReadU32();
    p.page_size_expr = in.ReadU32();
    p.dep_slots = in.ReadRange();
    return p;
}

void WriteModelDesc(BinaryWriter &out, const ModelDesc &m)
{
    out.WriteSlice(m.alias);
    out.WriteSlice(m.model_name);
    out.WriteU32(m.backing_slot_id);
    out.WriteU32(m.item_struct_layout);
    out.WriteU32(m.key_field_index);
    out.WriteRange(m.queries);
    out.WriteRange(m.pagers);
}

ModelDesc ReadModelDesc(BinaryReader &in)
{
    ModelDesc m;
    m.alias = in.ReadSlice();
    m.model_name = in.ReadSlice();
    m.backing_slot_id = in.ReadU32();
    m.item_struct_layout = in.ReadU32();
    m.key_field_index = in.ReadU32();
    m.queries = in.ReadRange();
    m.pagers = in.ReadRange();
    return m;
}

void ValidateModelMetricOps(const CompiledPackageIR &ir)
{
    for (const auto &op : ir.expr_ops) {
        if (op.opcode != ExprOpCode::LoadModelMetric) {
            continue;
        }
        if (op.arg_a >= static_cast<std::uint32_t>(ModelMetricKind::Count)) {
            throw std::runtime_error("Corrupt .pir LoadModelMetric kind");
        }
        const auto kind = static_cast<ModelMetricKind>(op.arg_a);
        if (kind == ModelMetricKind::ModelCount || kind == ModelMetricKind::ModelEmpty) {
            if (op.arg_b >= ir.models.size()) {
                throw std::runtime_error("Corrupt .pir LoadModelMetric model index");
            }
        } else if (kind == ModelMetricKind::QueryCount || kind == ModelMetricKind::QueryEmpty) {
            if (op.arg_b >= ir.model_queries.size()) {
                throw std::runtime_error("Corrupt .pir LoadModelMetric query index");
            }
        } else if (op.arg_b >= ir.model_pagers.size()) {
            throw std::runtime_error("Corrupt .pir LoadModelMetric pager index");
        }
    }
}

void ValidateKeyedListSources(const CompiledPackageIR &ir)
{
    for (const auto &list : ir.keyed_lists) {
        switch (list.source_kind) {
        case ListSourceKind::SlotList:
            if (list.source_slot >= ir.slots.size()) {
                throw std::runtime_error("Corrupt .pir keyed list slot index");
            }
            break;
        case ListSourceKind::ModelItems:
            if (list.source_index >= ir.models.size()) {
                throw std::runtime_error("Corrupt .pir keyed list model index");
            }
            break;
        case ListSourceKind::ModelQuery:
            if (list.source_index >= ir.model_queries.size()) {
                throw std::runtime_error("Corrupt .pir keyed list query index");
            }
            break;
        case ListSourceKind::ModelPagerItems:
        case ListSourceKind::ModelPagerPages:
            if (list.source_index >= ir.model_pagers.size()) {
                throw std::runtime_error("Corrupt .pir keyed list pager index");
            }
            break;
        case ListSourceKind::NestedField:
            if (list.item_struct_layout >= ir.struct_layouts.size()) {
                throw std::runtime_error("Corrupt .pir nested list struct layout");
            }
            break;
        default:
            throw std::runtime_error("Corrupt .pir keyed list source kind");
        }
    }
}

} // namespace

void WriteModelSections(BinaryWriter &w, const CompiledPackageIR &ir)
{
    WriteVector(w, ir.model_dep_slots, [](BinaryWriter &out, std::uint32_t v) { out.WriteU32(v); });
    WriteVector(w, ir.model_queries, WriteModelQuery);
    WriteVector(w, ir.model_pagers, WriteModelPager);
    WriteVector(w, ir.models, WriteModelDesc);
}

void ReadAndValidateModelSections(BinaryReader &r, CompiledPackageIR &ir)
{
    ir.model_dep_slots = ReadVector<std::uint32_t>(r, kPirVectorLimit,
                                                   [](BinaryReader &in) { return in.ReadU32(); });
    ir.model_queries = ReadVector<ModelQueryDesc>(r, kPirVectorLimit, ReadModelQuery);
    ir.model_pagers = ReadVector<ModelPagerDesc>(r, kPirVectorLimit, ReadModelPager);
    ir.models = ReadVector<ModelDesc>(r, kPirVectorLimit, ReadModelDesc);

    for (const std::uint32_t slot_id : ir.model_dep_slots) {
        if (slot_id >= ir.slots.size()) {
            throw std::runtime_error("Corrupt .pir model dependency slot index");
        }
    }

    for (const auto &m : ir.models) {
        if (m.backing_slot_id >= ir.slots.size() ||
            ir.slots[m.backing_slot_id].type != ValueType::List ||
            m.item_struct_layout >= ir.struct_layouts.size() ||
            m.key_field_index >= ir.struct_layouts[m.item_struct_layout].fields.count ||
            !RangeInBounds(m.queries, ir.model_queries.size()) ||
            !RangeInBounds(m.pagers, ir.model_pagers.size())) {
            throw std::runtime_error("Corrupt .pir model descriptor");
        }
    }

    for (std::size_t i = 0; i < ir.model_queries.size(); ++i) {
        const auto &q = ir.model_queries[i];
        if (q.model_index >= ir.models.size() ||
            (q.source_query != kInvalidIndex && q.source_query >= i) ||
            (q.where_expr != kInvalidIndex && q.where_expr >= ir.exprs.size()) ||
            (q.order_by_expr != kInvalidIndex && q.order_by_expr >= ir.exprs.size()) ||
            !RangeInBounds(q.dep_slots, ir.model_dep_slots.size())) {
            throw std::runtime_error("Corrupt .pir model query descriptor");
        }
    }

    for (const auto &p : ir.model_pagers) {
        if (p.model_index >= ir.models.size() ||
            (p.source_query != kInvalidIndex && p.source_query >= ir.model_queries.size()) ||
            p.page_expr >= ir.exprs.size() || p.page_size_expr >= ir.exprs.size() ||
            !RangeInBounds(p.dep_slots, ir.model_dep_slots.size())) {
            throw std::runtime_error("Corrupt .pir model pager descriptor");
        }
    }

    ValidateModelMetricOps(ir);
    ValidateKeyedListSources(ir);
}

} // namespace prism::ir::detail
