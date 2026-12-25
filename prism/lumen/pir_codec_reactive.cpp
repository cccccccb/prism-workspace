#include "pir_codec_p.hpp"

#include <array>
#include <cmath>
#include <stdexcept>

namespace prism::ir::detail {

namespace {

bool RangeInBounds(IndexRange range, std::size_t total) noexcept
{
    return range.offset <= total && range.count <= total - range.offset;
}

void WriteReactiveExpr(BinaryWriter &out, const ReactiveExprDesc &expr)
{
    out.WriteRange(expr.ops);
    out.WriteU16(expr.max_stack);
    out.WriteU8(expr.local_count);
    out.WriteU8(expr.domains);
}

ReactiveExprDesc ReadReactiveExpr(BinaryReader &in)
{
    ReactiveExprDesc expr;
    expr.ops = in.ReadRange();
    expr.max_stack = in.ReadU16();
    expr.local_count = in.ReadU8();
    expr.domains = in.ReadU8();
    return expr;
}

void WriteReactiveOp(BinaryWriter &out, const ReactiveOpDesc &op)
{
    out.WriteU8(static_cast<std::uint8_t>(op.opcode));
    out.WriteU16(op.arg_a);
    out.WriteU16(op.arg_b);
    out.WriteF64(op.imm);
}

ReactiveOpDesc ReadReactiveOp(BinaryReader &in)
{
    ReactiveOpDesc op;
    op.opcode = static_cast<ui::ReactiveOpCode>(in.ReadU8());
    op.arg_a = in.ReadU16();
    op.arg_b = in.ReadU16();
    op.imm = in.ReadF64();
    return op;
}

void WriteReactiveChannel(BinaryWriter &out, const ReactiveChannelDesc &ch)
{
    out.WriteSlice(ch.name);
    WriteReactiveExpr(out, ch.target_expr);
    out.WriteSlice(ch.motion_name);
    out.WriteF64(ch.follow_ratio);
    out.WriteF64(ch.follow_damping);
    out.WriteU8(ch.has_snap ? 1U : 0U);
    if (ch.has_snap) {
        WriteReactiveExpr(out, ch.snap_expr);
    }
}

ReactiveChannelDesc ReadReactiveChannel(BinaryReader &in)
{
    ReactiveChannelDesc ch;
    ch.name = in.ReadSlice();
    ch.target_expr = ReadReactiveExpr(in);
    ch.motion_name = in.ReadSlice();
    ch.follow_ratio = in.ReadF64();
    ch.follow_damping = in.ReadF64();
    ch.has_snap = in.ReadU8() != 0U;
    if (ch.has_snap) {
        ch.snap_expr = ReadReactiveExpr(in);
    }
    return ch;
}

void WriteReactiveBinding(BinaryWriter &out, const ReactiveBindingDesc &b)
{
    out.WriteU8(static_cast<std::uint8_t>(b.target_kind));
    out.WriteU8(static_cast<std::uint8_t>(b.prop_kind));
    out.WriteU16(static_cast<std::uint16_t>(b.prop));
    WriteReactiveExpr(out, b.value_expr);
    out.WriteU8(b.has_where ? 1U : 0U);
    if (b.has_where) {
        WriteReactiveExpr(out, b.where_expr);
    }
}

ReactiveBindingDesc ReadReactiveBinding(BinaryReader &in)
{
    ReactiveBindingDesc b;
    b.target_kind = static_cast<ui::ReactiveTargetKind>(in.ReadU8());
    b.prop_kind = static_cast<ui::ReactivePropKind>(in.ReadU8());
    b.prop = static_cast<PropId>(in.ReadU16());
    b.value_expr = ReadReactiveExpr(in);
    b.has_where = in.ReadU8() != 0U;
    if (b.has_where) {
        b.where_expr = ReadReactiveExpr(in);
    }
    return b;
}

void WriteReactiveWatch(BinaryWriter &out, const ReactiveWatchDesc &w)
{
    WriteReactiveExpr(out, w.condition_expr);
    out.WriteU8(static_cast<std::uint8_t>(w.event_kind));
    out.WriteU32(w.event_target_id);
}

ReactiveWatchDesc ReadReactiveWatch(BinaryReader &in)
{
    ReactiveWatchDesc w;
    w.condition_expr = ReadReactiveExpr(in);
    w.event_kind = static_cast<ui::ReactiveWatchEventKind>(in.ReadU8());
    w.event_target_id = in.ReadU32();
    return w;
}

void WriteReactiveBehavior(BinaryWriter &out, const ReactiveBehaviorDesc &b)
{
    out.WriteSlice(b.name);
    out.WriteRange(b.params);
    out.WriteRange(b.ref_keys);
    out.WriteRange(b.channels);
    out.WriteRange(b.bindings);
    out.WriteRange(b.watches);
    out.WriteF64(b.pad_cross_neg);
    out.WriteF64(b.pad_cross_pos);
    out.WriteF64(b.pad_main);
}

ReactiveBehaviorDesc ReadReactiveBehavior(BinaryReader &in)
{
    ReactiveBehaviorDesc b;
    b.name = in.ReadSlice();
    b.params = in.ReadRange();
    b.ref_keys = in.ReadRange();
    b.channels = in.ReadRange();
    b.bindings = in.ReadRange();
    b.watches = in.ReadRange();
    b.pad_cross_neg = in.ReadF64();
    b.pad_cross_pos = in.ReadF64();
    b.pad_main = in.ReadF64();
    return b;
}

ui::SignalDomainMask ValidateDecodedExpr(const CompiledPackageIR &ir, const ReactiveExprDesc &expr,
                                         std::size_t channel_limit, std::size_t param_count,
                                         std::size_t ref_count)
{
    if (expr.ops.count == 0U || expr.ops.count > ui::kMaxReactiveOps ||
        !RangeInBounds(expr.ops, ir.reactive_ops.size()) ||
        expr.max_stack > ui::kMaxReactiveStack || expr.local_count > ui::kMaxReactiveLocals) {
        throw std::runtime_error("Corrupt .pir reactive expression bounds");
    }

    int sp = 0;
    ui::SignalDomainMask domains = 0U;
    for (std::uint32_t i = 0; i < expr.ops.count; ++i) {
        const auto &op = ir.reactive_ops[expr.ops.offset + i];
        switch (op.opcode) {
        case ui::ReactiveOpCode::PushConst:
            if (!std::isfinite(op.imm)) {
                throw std::runtime_error("Corrupt .pir reactive constant");
            }
            ++sp;
            break;
        case ui::ReactiveOpCode::LoadSignal:
            if (op.arg_a > static_cast<std::uint16_t>(ui::SignalScope::Child) ||
                op.arg_b >= ui::kSignalKindCount) {
                throw std::runtime_error("Corrupt .pir reactive signal opcode");
            }
            domains |=
                ui::SignalDomainBit(ui::SignalDomainOf(static_cast<ui::SignalKind>(op.arg_b)));
            ++sp;
            break;
        case ui::ReactiveOpCode::LoadRefSignal:
            if (op.arg_a >= ref_count || op.arg_b >= ui::kSignalKindCount) {
                throw std::runtime_error("Corrupt .pir reactive ref signal opcode");
            }
            domains |=
                ui::SignalDomainBit(ui::SignalDomainOf(static_cast<ui::SignalKind>(op.arg_b)));
            ++sp;
            break;
        case ui::ReactiveOpCode::LoadChannel:
            if (op.arg_a >= channel_limit) {
                throw std::runtime_error("Corrupt .pir reactive channel index");
            }
            domains |= ui::SignalDomainBit(ui::SignalDomain::Channel);
            ++sp;
            break;
        case ui::ReactiveOpCode::LoadParam:
            if (op.arg_a >= param_count) {
                throw std::runtime_error("Corrupt .pir reactive parameter index");
            }
            domains |= ui::SignalDomainBit(ui::SignalDomain::Param);
            ++sp;
            break;
        case ui::ReactiveOpCode::LoadLocal:
            if (op.arg_a >= ui::kMaxReactiveLocals) {
                throw std::runtime_error("Corrupt .pir reactive local index");
            }
            ++sp;
            break;
        case ui::ReactiveOpCode::StoreLocal:
            if (op.arg_a >= ui::kMaxReactiveLocals || sp < 1) {
                throw std::runtime_error("Corrupt .pir reactive StoreLocal");
            }
            --sp;
            break;
        case ui::ReactiveOpCode::Neg:
        case ui::ReactiveOpCode::Not:
            if (sp < 1) {
                throw std::runtime_error("Corrupt .pir reactive stack underflow");
            }
            break;
        case ui::ReactiveOpCode::Add:
        case ui::ReactiveOpCode::Sub:
        case ui::ReactiveOpCode::Mul:
        case ui::ReactiveOpCode::Div:
        case ui::ReactiveOpCode::Mod:
        case ui::ReactiveOpCode::Lt:
        case ui::ReactiveOpCode::Le:
        case ui::ReactiveOpCode::Gt:
        case ui::ReactiveOpCode::Ge:
        case ui::ReactiveOpCode::Eq:
        case ui::ReactiveOpCode::Ne:
        case ui::ReactiveOpCode::And:
        case ui::ReactiveOpCode::Or:
            if (sp < 2) {
                throw std::runtime_error("Corrupt .pir reactive stack underflow");
            }
            --sp;
            break;
        case ui::ReactiveOpCode::Select:
            if (sp < 3) {
                throw std::runtime_error("Corrupt .pir reactive Select underflow");
            }
            sp -= 2;
            break;
        case ui::ReactiveOpCode::CallMath: {
            if (op.arg_a >= static_cast<std::uint16_t>(ui::ReactiveMathFn::Count)) {
                throw std::runtime_error("Corrupt .pir reactive math opcode");
            }
            const auto expected =
                ui::ExpectedReactiveMathArity(static_cast<ui::ReactiveMathFn>(op.arg_a));
            if (op.arg_b != expected || sp < static_cast<int>(expected)) {
                throw std::runtime_error("Corrupt .pir reactive math arity");
            }
            sp -= static_cast<int>(expected) - 1;
            break;
        }
        default:
            throw std::runtime_error("Corrupt .pir reactive opcode");
        }
        if (sp > static_cast<int>(ui::kMaxReactiveStack)) {
            throw std::runtime_error("Corrupt .pir reactive stack overflow");
        }
    }

    if (sp != 1) {
        throw std::runtime_error("Corrupt .pir reactive expression final stack depth");
    }
    return domains;
}

ui::SignalDomainMask ResolveDecodedTransitiveDomains(
    const CompiledPackageIR &ir, const ReactiveExprDesc &expr, ui::SignalDomainMask direct,
    const std::array<ui::SignalDomainMask, ui::kMaxReactiveChannels> &channel_domains,
    std::size_t channel_count) noexcept
{
    ui::SignalDomainMask full = direct;
    for (std::uint32_t i = 0; i < expr.ops.count; ++i) {
        const auto &op = ir.reactive_ops[expr.ops.offset + i];
        if (op.opcode == ui::ReactiveOpCode::LoadChannel && op.arg_a < channel_count) {
            full |= channel_domains[op.arg_a];
        }
    }
    return full;
}

} // namespace

void WriteReactiveSections(BinaryWriter &w, const CompiledPackageIR &ir)
{
    WriteVector(w, ir.reactive_ops, WriteReactiveOp);
    WriteVector(w, ir.reactive_params, [](BinaryWriter &out, double v) { out.WriteF64(v); });
    WriteVector(w, ir.reactive_ref_keys,
                [](BinaryWriter &out, std::uint64_t v) { out.WriteU64(v); });
    WriteVector(w, ir.reactive_channels, WriteReactiveChannel);
    WriteVector(w, ir.reactive_bindings, WriteReactiveBinding);
    WriteVector(w, ir.reactive_watches, WriteReactiveWatch);
    WriteVector(w, ir.reactive_behaviors, WriteReactiveBehavior);
}

void ReadAndValidateReactiveSections(BinaryReader &r, CompiledPackageIR &ir)
{
    ir.reactive_ops = ReadVector<ReactiveOpDesc>(r, kPirVectorLimit, ReadReactiveOp);
    ir.reactive_params =
        ReadVector<double>(r, kPirVectorLimit, [](BinaryReader &in) { return in.ReadF64(); });
    ir.reactive_ref_keys = ReadVector<std::uint64_t>(r, kPirVectorLimit,
                                                     [](BinaryReader &in) { return in.ReadU64(); });
    ir.reactive_channels = ReadVector<ReactiveChannelDesc>(r, kPirVectorLimit, ReadReactiveChannel);
    ir.reactive_bindings = ReadVector<ReactiveBindingDesc>(r, kPirVectorLimit, ReadReactiveBinding);
    ir.reactive_watches = ReadVector<ReactiveWatchDesc>(r, kPirVectorLimit, ReadReactiveWatch);
    ir.reactive_behaviors =
        ReadVector<ReactiveBehaviorDesc>(r, kPirVectorLimit, ReadReactiveBehavior);

    for (const double p : ir.reactive_params) {
        if (!std::isfinite(p)) {
            throw std::runtime_error("Corrupt .pir reactive parameter");
        }
    }
    for (const std::uint64_t ref_node : ir.reactive_ref_keys) {
        if (ref_node >= ir.nodes.size()) {
            throw std::runtime_error("Corrupt .pir reactive ref target node index");
        }
    }

    for (const auto &beh : ir.reactive_behaviors) {
        if (!RangeInBounds(beh.params, ir.reactive_params.size()) ||
            beh.params.count > ui::kMaxReactiveParams ||
            !RangeInBounds(beh.ref_keys, ir.reactive_ref_keys.size()) ||
            beh.ref_keys.count > ui::kMaxReactiveRefs ||
            !RangeInBounds(beh.channels, ir.reactive_channels.size()) ||
            beh.channels.count > ui::kMaxReactiveChannels ||
            !RangeInBounds(beh.bindings, ir.reactive_bindings.size()) ||
            !RangeInBounds(beh.watches, ir.reactive_watches.size()) ||
            !std::isfinite(beh.pad_cross_neg) || beh.pad_cross_neg < 0.0 ||
            beh.pad_cross_neg > 256.0 || !std::isfinite(beh.pad_cross_pos) ||
            beh.pad_cross_pos < 0.0 || beh.pad_cross_pos > 256.0 || !std::isfinite(beh.pad_main) ||
            beh.pad_main < 0.0 || beh.pad_main > 256.0) {
            throw std::runtime_error("Corrupt .pir reactive behavior descriptor");
        }

        std::array<ui::SignalDomainMask, ui::kMaxReactiveChannels> channel_domains{};
        for (std::uint32_t ci = 0; ci < beh.channels.count; ++ci) {
            const auto &ch = ir.reactive_channels[beh.channels.offset + ci];
            if (ch.motion_name.length == 0U || !std::isfinite(ch.follow_ratio) ||
                ch.follow_ratio < 0.0 || ch.follow_ratio > 2.0 ||
                !std::isfinite(ch.follow_damping) || ch.follow_damping < 0.2 ||
                ch.follow_damping > 2.0) {
                throw std::runtime_error("Corrupt .pir reactive channel descriptor");
            }
            ui::SignalDomainMask dom =
                ValidateDecodedExpr(ir, ch.target_expr, ci, beh.params.count, beh.ref_keys.count);
            dom = ResolveDecodedTransitiveDomains(ir, ch.target_expr, dom, channel_domains, ci);
            if (ch.has_snap) {
                const auto sdom =
                    ValidateDecodedExpr(ir, ch.snap_expr, ci, beh.params.count, beh.ref_keys.count);
                dom |= ResolveDecodedTransitiveDomains(ir, ch.snap_expr, sdom, channel_domains, ci);
            }
            channel_domains[ci] = dom;
        }

        for (std::uint32_t bi = 0; bi < beh.bindings.count; ++bi) {
            const auto &b = ir.reactive_bindings[beh.bindings.offset + bi];
            if (b.target_kind > ui::ReactiveTargetKind::Child ||
                b.prop_kind > ui::ReactivePropKind::AxisLayoutScale ||
                static_cast<std::size_t>(b.prop) >= ui::kPropCount) {
                throw std::runtime_error("Corrupt .pir reactive binding descriptor");
            }
            const auto vdom = ValidateDecodedExpr(ir, b.value_expr, beh.channels.count,
                                                  beh.params.count, beh.ref_keys.count);
            ui::SignalDomainMask full = ResolveDecodedTransitiveDomains(
                ir, b.value_expr, vdom, channel_domains, beh.channels.count);
            if (b.has_where) {
                const auto wdom = ValidateDecodedExpr(ir, b.where_expr, beh.channels.count,
                                                      beh.params.count, beh.ref_keys.count);
                full |= ResolveDecodedTransitiveDomains(ir, b.where_expr, wdom, channel_domains,
                                                        beh.channels.count);
            }
            if (ui::ReactivePropAffectsLayout(b.prop_kind, b.prop) &&
                ui::HasSignalDomain(full, ui::SignalDomain::Live)) {
                throw std::runtime_error(
                    "Corrupt .pir reactive binding violates Rest-vs-Live layout invariant");
            }
        }

        for (std::uint32_t wi = 0; wi < beh.watches.count; ++wi) {
            const auto &w = ir.reactive_watches[beh.watches.offset + wi];
            (void)ValidateDecodedExpr(ir, w.condition_expr, beh.channels.count, beh.params.count,
                                      beh.ref_keys.count);
            const bool valid_action = w.event_kind == ui::ReactiveWatchEventKind::ActionCall &&
                                      w.event_target_id < ir.action_calls.size();
            const bool valid_mut = w.event_kind == ui::ReactiveWatchEventKind::LocalMutation &&
                                   w.event_target_id < ir.local_mutations.size();
            if (!valid_action && !valid_mut) {
                throw std::runtime_error("Corrupt .pir reactive watch target");
            }
        }
    }

    for (const auto &node : ir.nodes) {
        if (!RangeInBounds(node.behaviors, ir.reactive_behaviors.size()) ||
            node.behaviors.count > ui::kMaxReactiveBehaviorsPerNode) {
            throw std::runtime_error("Corrupt .pir template node behavior range");
        }
    }
}

} // namespace prism::ir::detail
