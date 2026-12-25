#include "runtime_blueprint_p.hpp"

namespace prism::lumen::detail {

namespace {

runtime::ReactiveExpr ConvertReactiveExpr(const ir::CompiledPackageIR &ir,
                                          const ir::ReactiveExprDesc &desc)
{
    runtime::ReactiveExpr out;
    out.max_stack = desc.max_stack;
    out.local_count = desc.local_count;
    out.domains = desc.domains;
    if (desc.ops.offset <= ir.reactive_ops.size() &&
        desc.ops.count <= ir.reactive_ops.size() - desc.ops.offset) {
        out.ops.reserve(desc.ops.count);
        for (std::uint32_t i = 0; i < desc.ops.count; ++i) {
            const auto &op = ir.reactive_ops[desc.ops.offset + i];
            out.ops.push_back({op.opcode, op.arg_a, op.arg_b, op.imm});
        }
    }
    return out;
}

runtime::EventBinding MaterializeWatchAction(const ir::CompiledPackageIR &ir,
                                             const ir::ReactiveWatchDesc &watch,
                                             bool has_item_context, std::uint32_t item_list_index,
                                             std::uint32_t item_list_slot,
                                             std::int64_t item_row_key)
{
    if (watch.event_kind == ui::ReactiveWatchEventKind::ActionCall &&
        watch.event_target_id < ir.action_calls.size()) {
        const auto &call = ir.action_calls[watch.event_target_id];
        const std::string action_name =
            call.action_id < ir.actions.size()
                ? std::string(ir.String(ir.actions[call.action_id].name))
                : std::string{};
        return runtime::EventBinding::LumenAction(action_name, watch.event_target_id,
                                                  has_item_context, item_list_index, item_list_slot,
                                                  item_row_key);
    }
    if (watch.event_kind == ui::ReactiveWatchEventKind::LocalMutation &&
        watch.event_target_id < ir.local_mutations.size()) {
        return runtime::EventBinding::LumenMutation(watch.event_target_id);
    }
    return {};
}

} // namespace

void MaterializeNodeBehaviors(const ir::CompiledPackageIR &ir, const ir::TemplateNode &node,
                              runtime::Blueprint &bp, bool has_item_context,
                              std::uint32_t item_list_index, std::uint32_t item_list_slot,
                              std::int64_t item_row_key)
{
    if (node.behaviors.count == 0U || node.behaviors.offset > ir.reactive_behaviors.size() ||
        node.behaviors.count > ir.reactive_behaviors.size() - node.behaviors.offset) {
        return;
    }

    bp.behaviors.reserve(node.behaviors.count);
    for (std::uint32_t bi = 0; bi < node.behaviors.count; ++bi) {
        const auto &desc = ir.reactive_behaviors[node.behaviors.offset + bi];
        runtime::ReactiveBehaviorSpec spec;
        spec.name = std::string(ir.String(desc.name));
        spec.engaged_pad_cross_neg = desc.pad_cross_neg;
        spec.engaged_pad_cross_pos = desc.pad_cross_pos;
        spec.engaged_pad_main = desc.pad_main;

        if (desc.params.offset <= ir.reactive_params.size() &&
            desc.params.count <= ir.reactive_params.size() - desc.params.offset) {
            spec.params.assign(ir.reactive_params.begin() + desc.params.offset,
                               ir.reactive_params.begin() + desc.params.offset + desc.params.count);
        }

        if (desc.ref_keys.offset <= ir.reactive_ref_keys.size() &&
            desc.ref_keys.count <= ir.reactive_ref_keys.size() - desc.ref_keys.offset) {
            spec.ref_source_keys.reserve(desc.ref_keys.count);
            for (std::uint32_t ri = 0; ri < desc.ref_keys.count; ++ri) {
                const auto target_node =
                    static_cast<std::uint32_t>(ir.reactive_ref_keys[desc.ref_keys.offset + ri]);
                spec.ref_source_keys.push_back(MakeNodeSourceKey(target_node, false, 0U, 0));
            }
        }

        if (desc.channels.offset <= ir.reactive_channels.size() &&
            desc.channels.count <= ir.reactive_channels.size() - desc.channels.offset) {
            spec.channels.reserve(desc.channels.count);
            for (std::uint32_t ci = 0; ci < desc.channels.count; ++ci) {
                const auto &ch = ir.reactive_channels[desc.channels.offset + ci];
                runtime::ReactiveChannelSpec ch_spec;
                ch_spec.name = std::string(ir.String(ch.name));
                ch_spec.target_expr = ConvertReactiveExpr(ir, ch.target_expr);
                ch_spec.motion = std::string(ir.String(ch.motion_name));
                ch_spec.follow_ratio = ch.follow_ratio;
                ch_spec.follow_damping = ch.follow_damping;
                if (ch.has_snap) {
                    ch_spec.snap_on_rising_expr = ConvertReactiveExpr(ir, ch.snap_expr);
                }
                spec.channels.push_back(std::move(ch_spec));
            }
        }

        if (desc.bindings.offset <= ir.reactive_bindings.size() &&
            desc.bindings.count <= ir.reactive_bindings.size() - desc.bindings.offset) {
            spec.bindings.reserve(desc.bindings.count);
            for (std::uint32_t ki = 0; ki < desc.bindings.count; ++ki) {
                const auto &b = ir.reactive_bindings[desc.bindings.offset + ki];
                runtime::ReactiveBindingSpec b_spec;
                b_spec.target_kind = b.target_kind;
                b_spec.target_prop = {b.prop_kind, b.prop};
                b_spec.value_expr = ConvertReactiveExpr(ir, b.value_expr);
                if (b.has_where) {
                    b_spec.where_expr = ConvertReactiveExpr(ir, b.where_expr);
                }
                spec.bindings.push_back(std::move(b_spec));
            }
        }

        if (desc.watches.offset <= ir.reactive_watches.size() &&
            desc.watches.count <= ir.reactive_watches.size() - desc.watches.offset) {
            spec.watches.reserve(desc.watches.count);
            for (std::uint32_t wi = 0; wi < desc.watches.count; ++wi) {
                const auto &w = ir.reactive_watches[desc.watches.offset + wi];
                runtime::ReactiveWatchSpec w_spec;
                w_spec.condition_expr = ConvertReactiveExpr(ir, w.condition_expr);
                w_spec.action = MaterializeWatchAction(ir, w, has_item_context, item_list_index,
                                                       item_list_slot, item_row_key);
                spec.watches.push_back(std::move(w_spec));
            }
        }

        bp.behaviors.push_back(std::move(spec));
    }
}

} // namespace prism::lumen::detail
