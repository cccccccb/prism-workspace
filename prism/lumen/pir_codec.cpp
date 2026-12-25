#include "prism/ir/compiled_package_ir.hpp"

#include "sha256_p.hpp"

#include <cmath>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace prism::ir {

namespace {

class BinaryWriter {
public:
    void WriteU8(std::uint8_t value)
    {
        bytes_.push_back(value);
    }

    void WriteU16(std::uint16_t value)
    {
        bytes_.push_back(static_cast<std::uint8_t>(value & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    }

    void WriteU32(std::uint32_t value)
    {
        bytes_.push_back(static_cast<std::uint8_t>(value & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
    }

    void WriteF64(double value)
    {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        WriteU32(static_cast<std::uint32_t>(bits & 0xFFFFFFFFULL));
        WriteU32(static_cast<std::uint32_t>((bits >> 32U) & 0xFFFFFFFFULL));
    }

    void WriteBytes(const void *data, std::size_t size)
    {
        const auto *ptr = static_cast<const std::uint8_t *>(data);
        bytes_.insert(bytes_.end(), ptr, ptr + size);
    }

    void WriteSlice(StringSlice slice)
    {
        WriteU32(slice.offset);
        WriteU32(slice.length);
    }

    void WriteRange(IndexRange range)
    {
        WriteU32(range.offset);
        WriteU32(range.count);
    }

    void WriteScalar(const ScalarValue &val)
    {
        WriteU8(static_cast<std::uint8_t>(val.kind));
        WriteF64(val.number_value);
        WriteU32(val.u32_a);
        WriteU32(val.u32_b);
    }

    std::vector<std::uint8_t> Take()
    {
        return std::move(bytes_);
    }

    std::span<const std::uint8_t> View() const noexcept
    {
        return bytes_;
    }

private:
    std::vector<std::uint8_t> bytes_;
};

class BinaryReader {
public:
    explicit BinaryReader(std::span<const std::uint8_t> bytes) : bytes_(bytes)
    {
    }

    std::uint8_t ReadU8()
    {
        Require(1);
        return bytes_[offset_++];
    }

    std::uint16_t ReadU16()
    {
        Require(2);
        const std::uint16_t v = static_cast<std::uint16_t>(bytes_[offset_]) |
                                (static_cast<std::uint16_t>(bytes_[offset_ + 1]) << 8U);
        offset_ += 2;
        return v;
    }

    std::uint32_t ReadU32()
    {
        Require(4);
        const std::uint32_t v = static_cast<std::uint32_t>(bytes_[offset_]) |
                                (static_cast<std::uint32_t>(bytes_[offset_ + 1]) << 8U) |
                                (static_cast<std::uint32_t>(bytes_[offset_ + 2]) << 16U) |
                                (static_cast<std::uint32_t>(bytes_[offset_ + 3]) << 24U);
        offset_ += 4;
        return v;
    }

    double ReadF64()
    {
        const std::uint64_t lo = ReadU32();
        const std::uint64_t hi = ReadU32();
        const std::uint64_t bits = lo | (hi << 32U);
        double out = 0.0;
        std::memcpy(&out, &bits, sizeof(out));
        return out;
    }

    void ReadBytes(void *dst, std::size_t size)
    {
        Require(size);
        std::memcpy(dst, bytes_.data() + offset_, size);
        offset_ += size;
    }

    StringSlice ReadSlice()
    {
        const std::uint32_t off = ReadU32();
        const std::uint32_t len = ReadU32();
        return {off, len};
    }

    IndexRange ReadRange()
    {
        const std::uint32_t off = ReadU32();
        const std::uint32_t cnt = ReadU32();
        return {off, cnt};
    }

    ScalarValue ReadScalar()
    {
        ScalarValue val;
        val.kind = static_cast<ValueKind>(ReadU8());
        val.number_value = ReadF64();
        val.u32_a = ReadU32();
        val.u32_b = ReadU32();
        return val;
    }

    std::size_t Remaining() const noexcept
    {
        return bytes_.size() - offset_;
    }

private:
    void Require(std::size_t count) const
    {
        if (count > bytes_.size() - offset_) {
            throw std::runtime_error("Truncated .pir binary payload");
        }
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t offset_{0};
};

static void WritePropAssign(BinaryWriter &w, const PropAssign &p)
{
    w.WriteU16(static_cast<std::uint16_t>(p.prop));
    w.WriteScalar(p.value);
}

static PropAssign ReadPropAssign(BinaryReader &r)
{
    PropAssign p;
    p.prop = static_cast<PropId>(r.ReadU16());
    p.value = r.ReadScalar();
    return p;
}

static void WriteLifecyclePose(BinaryWriter &out, const LifecyclePoseDesc &pose)
{
    out.WriteRange(pose.props);
    out.WriteSlice(pose.motion_name);
}

static LifecyclePoseDesc ReadLifecyclePose(BinaryReader &in)
{
    LifecyclePoseDesc pose;
    pose.props = in.ReadRange();
    pose.motion_name = in.ReadSlice();
    return pose;
}

static void WriteMagnifyDesc(BinaryWriter &out, const MagnifyDesc &mag)
{
    out.WriteU8(mag.enabled ? 1U : 0U);
    if (mag.enabled) {
        out.WriteF64(mag.scale);
        out.WriteF64(mag.lift);
        out.WriteF64(mag.radius);
        out.WriteSlice(mag.motion_name);
    }
}

static MagnifyDesc ReadMagnifyDesc(BinaryReader &in)
{
    MagnifyDesc mag;
    mag.enabled = in.ReadU8() != 0U;
    if (mag.enabled) {
        mag.scale = in.ReadF64();
        mag.lift = in.ReadF64();
        mag.radius = in.ReadF64();
        mag.motion_name = in.ReadSlice();
        if (mag.motion_name.length == 0U || !std::isfinite(mag.scale) || mag.scale < 1.0 ||
            mag.scale > 2.5 || !std::isfinite(mag.lift) || mag.lift < -64.0 || mag.lift > 64.0 ||
            !std::isfinite(mag.radius) || mag.radius < 16.0 || mag.radius > 512.0) {
            throw std::runtime_error("Corrupt PIR magnify descriptor");
        }
    }
    return mag;
}

static void WritePresetDesc(BinaryWriter &out, const PresetDesc &p)
{
    out.WriteSlice(p.name);
    out.WriteRange(p.base_props);
    out.WriteRange(p.state_overrides);
    out.WriteRange(p.transitions);
    out.WriteU8(p.focus_ring.enabled ? 1U : 0U);
    out.WriteF64(p.focus_ring.corner_radius);
    out.WriteF64(p.focus_ring.border_width);
    out.WriteSlice(p.focus_ring.border_color_token);
    out.WriteSlice(p.focus_ring.motion_name);
    WriteLifecyclePose(out, p.enter_pose);
    WriteLifecyclePose(out, p.exit_pose);
}

static PresetDesc ReadPresetDesc(BinaryReader &in)
{
    PresetDesc p;
    p.name = in.ReadSlice();
    p.base_props = in.ReadRange();
    p.state_overrides = in.ReadRange();
    p.transitions = in.ReadRange();
    p.focus_ring.enabled = in.ReadU8() != 0U;
    p.focus_ring.corner_radius = in.ReadF64();
    p.focus_ring.border_width = in.ReadF64();
    p.focus_ring.border_color_token = in.ReadSlice();
    p.focus_ring.motion_name = in.ReadSlice();
    p.enter_pose = ReadLifecyclePose(in);
    p.exit_pose = ReadLifecyclePose(in);
    return p;
}

static void WriteTemplateNode(BinaryWriter &out, const TemplateNode &n)
{
    out.WriteU8(static_cast<std::uint8_t>(n.kind));
    out.WriteU32(n.parent);
    out.WriteU32(n.first_child);
    out.WriteU32(n.next_sibling);
    out.WriteU32(n.preset_id);
    out.WriteU32(n.chunk_id);
    out.WriteU32(n.control_flow_index);
    out.WriteU32(n.key_expr);
    out.WriteRange(n.static_props);
    out.WriteRange(n.dynamic_bindings);
    out.WriteRange(n.transitions);
    WriteLifecyclePose(out, n.enter_pose);
    WriteLifecyclePose(out, n.exit_pose);
    WriteMagnifyDesc(out, n.magnify);
    out.WriteU8(static_cast<std::uint8_t>(n.purity));
    out.WriteU8(static_cast<std::uint8_t>((n.fixed_size ? 1U : 0U) | (n.has_backdrop ? 2U : 0U) |
                                          (n.needs_presentation_scope ? 4U : 0U)));
}

static TemplateNode ReadTemplateNode(BinaryReader &in)
{
    TemplateNode n;
    n.kind = static_cast<ControlKind>(in.ReadU8());
    n.parent = in.ReadU32();
    n.first_child = in.ReadU32();
    n.next_sibling = in.ReadU32();
    n.preset_id = in.ReadU32();
    n.chunk_id = in.ReadU32();
    n.control_flow_index = in.ReadU32();
    n.key_expr = in.ReadU32();
    n.static_props = in.ReadRange();
    n.dynamic_bindings = in.ReadRange();
    n.transitions = in.ReadRange();
    n.enter_pose = ReadLifecyclePose(in);
    n.exit_pose = ReadLifecyclePose(in);
    n.magnify = ReadMagnifyDesc(in);
    n.purity = static_cast<Purity>(in.ReadU8());
    const std::uint8_t flags = in.ReadU8();
    n.fixed_size = (flags & 1U) != 0U;
    n.has_backdrop = (flags & 2U) != 0U;
    n.needs_presentation_scope = (flags & 4U) != 0U;
    return n;
}

static void WriteChunkDesc(BinaryWriter &out, const ChunkDesc &c)
{
    out.WriteU32(c.root_node);
    out.WriteU32(c.node_count);
    out.WriteU8(static_cast<std::uint8_t>(c.purity));
    out.WriteU8(static_cast<std::uint8_t>(c.cache_hint));
    out.WriteU16(c.estimated_draws);
    out.WriteU8(static_cast<std::uint8_t>((c.has_backdrop ? 1U : 0U) |
                                          (c.has_text_input ? 2U : 0U) |
                                          (c.needs_presentation_scope ? 4U : 0U)));
}

static ChunkDesc ReadChunkDesc(BinaryReader &in)
{
    ChunkDesc c;
    c.root_node = in.ReadU32();
    c.node_count = in.ReadU32();
    c.purity = static_cast<Purity>(in.ReadU8());
    c.cache_hint = static_cast<CacheEligibility>(in.ReadU8());
    c.estimated_draws = in.ReadU16();
    const std::uint8_t flags = in.ReadU8();
    c.has_backdrop = (flags & 1U) != 0U;
    c.has_text_input = (flags & 2U) != 0U;
    c.needs_presentation_scope = (flags & 4U) != 0U;
    return c;
}

template <typename T, typename WriteFn>
static void WriteVector(BinaryWriter &w, const std::vector<T> &vec, WriteFn &&fn)
{
    w.WriteU32(static_cast<std::uint32_t>(vec.size()));
    for (const auto &item : vec) {
        fn(w, item);
    }
}

template <typename T, typename ReadFn>
static std::vector<T> ReadVector(BinaryReader &r, std::size_t max_count, ReadFn &&fn)
{
    const std::uint32_t count = r.ReadU32();
    if (count > max_count) {
        throw std::runtime_error(".pir vector count exceeds safety limit");
    }
    std::vector<T> vec;
    vec.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        vec.push_back(fn(r));
    }
    return vec;
}

} // namespace

std::string_view CompiledPackageIR::String(StringSlice slice) const noexcept
{
    if (slice.offset > string_pool.size() || slice.length > string_pool.size() - slice.offset) {
        return {};
    }
    return {string_pool.data() + slice.offset, slice.length};
}

std::vector<std::uint8_t> EncodePackageIR(const CompiledPackageIR &ir)
{
    BinaryWriter w;
    w.WriteU32(ir.magic);
    w.WriteU32(ir.format_version);
    w.WriteU8(static_cast<std::uint8_t>(ir.kind));
    w.WriteSlice(ir.app_name);
    w.WriteBytes(ir.content_digest.bytes.data(), ir.content_digest.bytes.size());
    w.WriteU32(ir.root_node);

    w.WriteU32(static_cast<std::uint32_t>(ir.string_pool.size()));
    if (!ir.string_pool.empty()) {
        w.WriteBytes(ir.string_pool.data(), ir.string_pool.size());
    }

    WriteVector(w, ir.preset_props, WritePropAssign);
    WriteVector(w, ir.state_overrides, [](BinaryWriter &out, const StateOverrideDesc &s) {
        out.WriteU8(static_cast<std::uint8_t>(s.trigger));
        out.WriteRange(s.props);
    });
    WriteVector(w, ir.transitions, [](BinaryWriter &out, const TransitionDesc &t) {
        out.WriteU16(static_cast<std::uint16_t>(t.prop));
        out.WriteSlice(t.motion_name);
    });
    WriteVector(w, ir.presets, WritePresetDesc);
    WriteVector(w, ir.assets, [](BinaryWriter &out, const AssetDesc &a) {
        out.WriteSlice(a.logical_path);
        out.WriteSlice(a.resolved_relative_path);
        out.WriteBytes(a.content_digest.bytes.data(), a.content_digest.bytes.size());
    });
    WriteVector(w, ir.gradient_stops, [](BinaryWriter &out, const CompiledGradientStopDesc &s) {
        out.WriteF64(s.offset);
        out.WriteU32(s.rgba);
        out.WriteSlice(s.theme_token);
    });
    WriteVector(w, ir.gradients, [](BinaryWriter &out, const CompiledGradientDesc &g) {
        out.WriteU8(g.kind);
        out.WriteU8(g.uses_theme_token ? 1U : 0U);
        out.WriteF64(g.angle_deg);
        out.WriteRange(g.stops);
    });
    WriteVector(w, ir.expr_ops, [](BinaryWriter &out, const ExprOp &op) {
        out.WriteU8(static_cast<std::uint8_t>(op.opcode));
        out.WriteU32(op.arg_a);
        out.WriteU32(op.arg_b);
        out.WriteF64(op.number_arg);
    });
    WriteVector(w, ir.exprs, [](BinaryWriter &out, const ExprSlice &e) {
        out.WriteRange(e.ops);
        out.WriteU8(static_cast<std::uint8_t>(e.result_type));
        out.WriteU16(e.max_stack);
        out.WriteU16(e.step_count);
    });
    WriteVector(w, ir.struct_fields, [](BinaryWriter &out, const StructFieldDesc &f) {
        out.WriteSlice(f.name);
        out.WriteU8(static_cast<std::uint8_t>(f.type));
        out.WriteU32(f.nested_struct);
    });
    WriteVector(w, ir.struct_layouts, [](BinaryWriter &out, const StructLayoutDesc &s) {
        out.WriteSlice(s.name);
        out.WriteRange(s.fields);
    });
    WriteVector(w, ir.slots, [](BinaryWriter &out, const SlotDesc &s) {
        out.WriteSlice(s.name);
        out.WriteU8(static_cast<std::uint8_t>(s.type));
        out.WriteU32(s.struct_layout);
        out.WriteU8(s.is_local ? 1U : 0U);
        out.WriteScalar(s.initial_value);
    });
    WriteVector(w, ir.action_params, [](BinaryWriter &out, const ActionParamDesc &p) {
        out.WriteSlice(p.name);
        out.WriteU8(static_cast<std::uint8_t>(p.type));
    });
    WriteVector(w, ir.actions, [](BinaryWriter &out, const ActionDesc &a) {
        out.WriteSlice(a.name);
        out.WriteRange(a.params);
    });
    WriteVector(w, ir.action_arg_exprs,
                [](BinaryWriter &out, std::uint32_t v) { out.WriteU32(v); });
    WriteVector(w, ir.action_calls, [](BinaryWriter &out, const ActionCallDesc &c) {
        out.WriteU32(c.action_id);
        out.WriteRange(c.arg_exprs);
    });
    WriteVector(w, ir.local_mutations, [](BinaryWriter &out, const LocalMutationDesc &m) {
        out.WriteU8(static_cast<std::uint8_t>(m.kind));
        out.WriteU32(m.slot_id);
        out.WriteU32(m.value_expr);
    });
    WriteVector(w, ir.regions, [](BinaryWriter &out, const RegionDesc &r) {
        out.WriteSlice(r.name);
        out.WriteU32(r.root_node);
        out.WriteU8(static_cast<std::uint8_t>(r.phase));
    });
    WriteVector(w, ir.nodes, WriteTemplateNode);
    WriteVector(w, ir.static_props, WritePropAssign);
    WriteVector(w, ir.dyn_bindings, [](BinaryWriter &out, const DynamicBinding &d) {
        out.WriteU32(d.node_index);
        out.WriteU16(static_cast<std::uint16_t>(d.prop));
        out.WriteU32(d.expr_index);
        out.WriteU8(static_cast<std::uint8_t>(d.impact));
    });
    WriteVector(w, ir.conditionals, [](BinaryWriter &out, const ConditionalDesc &c) {
        out.WriteU32(c.node_index);
        out.WriteU32(c.condition_expr);
        out.WriteRange(c.then_children);
        out.WriteRange(c.else_children);
    });
    WriteVector(w, ir.keyed_lists, [](BinaryWriter &out, const KeyedListDesc &k) {
        out.WriteU32(k.node_index);
        out.WriteU32(k.source_slot);
        out.WriteU32(k.item_struct_layout);
        out.WriteU32(k.filter_expr);
        out.WriteU32(k.key_expr);
        out.WriteU32(k.template_root);
        out.WriteU32(k.max_items);
    });
    WriteVector(w, ir.slot_deps, [](BinaryWriter &out, const SlotDepEdge &e) {
        out.WriteU32(e.slot_id);
        out.WriteU32(e.template_node);
        out.WriteU32(e.binding_index);
        out.WriteU32(e.chunk_id);
        out.WriteU8(static_cast<std::uint8_t>(e.impact));
    });
    WriteVector(w, ir.chunks, WriteChunkDesc);
    WriteVector(w, ir.semantic_nodes, [](BinaryWriter &out, const SemanticNodeDesc &s) {
        out.WriteU32(s.template_node);
        out.WriteU8(static_cast<std::uint8_t>(s.role));
        out.WriteSlice(s.static_label);
        out.WriteU32(s.dynamic_label_expr);
        out.WriteU32(s.action_call_index);
        out.WriteU32(s.selected_expr);
    });

    const auto payload_digest = lumen::Sha256Hasher::Hash(w.View());
    w.WriteBytes(payload_digest.bytes.data(), payload_digest.bytes.size());
    return w.Take();
}

CompiledPackageIR DecodePackageIR(std::span<const std::uint8_t> bytes)
{
    if (bytes.size() < 48U) {
        throw std::runtime_error("Invalid .pir file: too small");
    }

    const std::size_t payload_size = bytes.size() - 32U;
    const auto expected = lumen::Sha256Hasher::Hash(bytes.subspan(0, payload_size));
    if (std::memcmp(expected.bytes.data(), bytes.data() + payload_size, 32U) != 0) {
        throw std::runtime_error("Invalid .pir file: SHA-256 integrity check failed");
    }

    BinaryReader r(bytes.subspan(0, payload_size));
    CompiledPackageIR ir;
    ir.magic = r.ReadU32();
    if (ir.magic != kPirMagic) {
        throw std::runtime_error("Invalid .pir file: bad magic");
    }
    ir.format_version = r.ReadU32();
    if (ir.format_version != kPirFormatVersion) {
        throw std::runtime_error("Unsupported .pir format version");
    }

    ir.kind = static_cast<PackageKind>(r.ReadU8());
    ir.app_name = r.ReadSlice();
    r.ReadBytes(ir.content_digest.bytes.data(), ir.content_digest.bytes.size());
    ir.root_node = r.ReadU32();

    const std::uint32_t pool_size = r.ReadU32();
    if (pool_size > 8U * 1024U * 1024U) {
        throw std::runtime_error(".pir string pool exceeds size limit");
    }
    ir.string_pool.resize(pool_size);
    if (pool_size > 0) {
        r.ReadBytes(ir.string_pool.data(), pool_size);
    }

    constexpr std::size_t kLimit = 131072U;
    ir.preset_props = ReadVector<PropAssign>(r, kLimit, ReadPropAssign);
    ir.state_overrides = ReadVector<StateOverrideDesc>(r, kLimit, [](BinaryReader &in) {
        return StateOverrideDesc{static_cast<StateTrigger>(in.ReadU8()), in.ReadRange()};
    });
    ir.transitions = ReadVector<TransitionDesc>(r, kLimit, [](BinaryReader &in) {
        return TransitionDesc{static_cast<PropId>(in.ReadU16()), in.ReadSlice()};
    });
    ir.presets = ReadVector<PresetDesc>(r, kLimit, ReadPresetDesc);
    ir.assets = ReadVector<AssetDesc>(r, kLimit, [](BinaryReader &in) {
        AssetDesc a;
        a.logical_path = in.ReadSlice();
        a.resolved_relative_path = in.ReadSlice();
        in.ReadBytes(a.content_digest.bytes.data(), a.content_digest.bytes.size());
        return a;
    });
    ir.gradient_stops = ReadVector<CompiledGradientStopDesc>(r, kLimit, [](BinaryReader &in) {
        return CompiledGradientStopDesc{in.ReadF64(), in.ReadU32(), in.ReadSlice()};
    });
    ir.gradients = ReadVector<CompiledGradientDesc>(r, kLimit, [](BinaryReader &in) {
        CompiledGradientDesc g;
        g.kind = in.ReadU8();
        g.uses_theme_token = in.ReadU8() != 0U;
        g.angle_deg = in.ReadF64();
        g.stops = in.ReadRange();
        return g;
    });
    for (const auto &g : ir.gradients) {
        if (g.kind > 2U || g.stops.count < 2U || g.stops.count > 8U ||
            g.stops.offset > ir.gradient_stops.size() ||
            g.stops.count > ir.gradient_stops.size() - g.stops.offset) {
            throw std::runtime_error("Invalid .pir compiled gradient descriptor");
        }
    }
    ir.expr_ops = ReadVector<ExprOp>(r, kLimit, [](BinaryReader &in) {
        return ExprOp{static_cast<ExprOpCode>(in.ReadU8()), in.ReadU32(), in.ReadU32(),
                      in.ReadF64()};
    });
    ir.exprs = ReadVector<ExprSlice>(r, kLimit, [](BinaryReader &in) {
        return ExprSlice{in.ReadRange(), static_cast<ValueType>(in.ReadU8()), in.ReadU16(),
                         in.ReadU16()};
    });
    ir.struct_fields = ReadVector<StructFieldDesc>(r, kLimit, [](BinaryReader &in) {
        return StructFieldDesc{in.ReadSlice(), static_cast<ValueType>(in.ReadU8()), in.ReadU32()};
    });
    ir.struct_layouts = ReadVector<StructLayoutDesc>(r, kLimit, [](BinaryReader &in) {
        return StructLayoutDesc{in.ReadSlice(), in.ReadRange()};
    });
    ir.slots = ReadVector<SlotDesc>(r, kLimit, [](BinaryReader &in) {
        return SlotDesc{in.ReadSlice(), static_cast<ValueType>(in.ReadU8()), in.ReadU32(),
                        in.ReadU8() != 0U, in.ReadScalar()};
    });
    ir.action_params = ReadVector<ActionParamDesc>(r, kLimit, [](BinaryReader &in) {
        return ActionParamDesc{in.ReadSlice(), static_cast<ValueType>(in.ReadU8())};
    });
    ir.actions = ReadVector<ActionDesc>(
        r, kLimit, [](BinaryReader &in) { return ActionDesc{in.ReadSlice(), in.ReadRange()}; });
    ir.action_arg_exprs =
        ReadVector<std::uint32_t>(r, kLimit, [](BinaryReader &in) { return in.ReadU32(); });
    ir.action_calls = ReadVector<ActionCallDesc>(
        r, kLimit, [](BinaryReader &in) { return ActionCallDesc{in.ReadU32(), in.ReadRange()}; });
    ir.local_mutations = ReadVector<LocalMutationDesc>(r, kLimit, [](BinaryReader &in) {
        return LocalMutationDesc{static_cast<LocalMutationKind>(in.ReadU8()), in.ReadU32(),
                                 in.ReadU32()};
    });
    ir.regions = ReadVector<RegionDesc>(r, kLimit, [](BinaryReader &in) {
        return RegionDesc{in.ReadSlice(), in.ReadU32(), static_cast<RegionPhase>(in.ReadU8())};
    });
    ir.nodes = ReadVector<TemplateNode>(r, kLimit, ReadTemplateNode);
    ir.static_props = ReadVector<PropAssign>(r, kLimit, ReadPropAssign);
    ir.dyn_bindings = ReadVector<DynamicBinding>(r, kLimit, [](BinaryReader &in) {
        return DynamicBinding{in.ReadU32(), static_cast<PropId>(in.ReadU16()), in.ReadU32(),
                              static_cast<ImpactFlags>(in.ReadU8())};
    });
    ir.conditionals = ReadVector<ConditionalDesc>(r, kLimit, [](BinaryReader &in) {
        return ConditionalDesc{in.ReadU32(), in.ReadU32(), in.ReadRange(), in.ReadRange()};
    });
    ir.keyed_lists = ReadVector<KeyedListDesc>(r, kLimit, [](BinaryReader &in) {
        return KeyedListDesc{in.ReadU32(), in.ReadU32(), in.ReadU32(), in.ReadU32(),
                             in.ReadU32(), in.ReadU32(), in.ReadU32()};
    });
    ir.slot_deps = ReadVector<SlotDepEdge>(r, kLimit, [](BinaryReader &in) {
        return SlotDepEdge{in.ReadU32(), in.ReadU32(), in.ReadU32(), in.ReadU32(),
                           static_cast<ImpactFlags>(in.ReadU8())};
    });
    ir.chunks = ReadVector<ChunkDesc>(r, kLimit, ReadChunkDesc);
    ir.semantic_nodes = ReadVector<SemanticNodeDesc>(r, kLimit, [](BinaryReader &in) {
        return SemanticNodeDesc{in.ReadU32(),   static_cast<A11yRole>(in.ReadU8()),
                                in.ReadSlice(), in.ReadU32(),
                                in.ReadU32(),   in.ReadU32()};
    });

    if (r.Remaining() != 0U) {
        throw std::runtime_error("Unexpected trailing bytes in .pir payload");
    }

    return ir;
}

IRSummary SummarizePackageIR(const CompiledPackageIR &ir)
{
    IRSummary s;
    s.encoded_bytes = EncodePackageIR(ir).size();
    s.string_pool_bytes = ir.string_pool.size();
    s.node_count = ir.nodes.size();
    s.preset_count = ir.presets.size();
    s.slot_count = ir.slots.size();
    s.action_count = ir.actions.size();
    s.region_count = ir.regions.size();
    s.keyed_list_count = ir.keyed_lists.size();
    s.expr_count = ir.exprs.size();
    s.slot_dep_count = ir.slot_deps.size();
    s.chunk_count = ir.chunks.size();
    s.semantic_node_count = ir.semantic_nodes.size();
    s.asset_count = ir.assets.size();

    for (const auto &chunk : ir.chunks) {
        if (chunk.cache_hint == CacheEligibility::StaticChunk) {
            ++s.static_chunk_count;
        } else if (chunk.cache_hint == CacheEligibility::SubtreeBoundary) {
            ++s.cache_boundary_count;
        }
    }

    return s;
}

std::string FormatDigestHex(const Sha256Digest &digest)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (const std::uint8_t b : digest.bytes) {
        out.push_back(kHex[(b >> 4U) & 0x0FU]);
        out.push_back(kHex[b & 0x0FU]);
    }
    return out;
}

} // namespace prism::ir
