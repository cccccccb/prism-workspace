#include "lowerer_p.hpp"
#include "reactive_expr_compiler_p.hpp"

#include "prism/compiler/error.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace prism::lumen {

namespace {

using detail::ActionParamBinding;
using detail::BehaviorParamEnv;
using detail::EvalStaticBehaviorNumber;
using detail::EvalStaticBehaviorString;
using detail::LetEntry;
using detail::ReactiveExprCompiler;
using detail::RefAlloc;
using detail::ResolveTransitiveDomains;

enum class HysteresisField : std::uint8_t {
    CrossNeg = 0,
    CrossPos = 1,
    Main = 2,
};

constexpr std::array<std::pair<std::string_view, HysteresisField>, 3> kHysteresisFields = {{
    {"crossNeg", HysteresisField::CrossNeg},
    {"crossPos", HysteresisField::CrossPos},
    {"main", HysteresisField::Main},
}};

std::optional<HysteresisField> FindHysteresisField(std::string_view name) noexcept
{
    for (const auto &[label, field] : kHysteresisFields) {
        if (label == name) {
            return field;
        }
    }
    return std::nullopt;
}

ActionParamBinding CompileWatchAction(IrLowerer &lowerer, std::uint32_t module_id,
                                      const Expr &action_expr, const EvalScope &caller_scope,
                                      const BehaviorParamEnv &env)
{
    if (const auto *ident = std::get_if<IdentExpr>(&action_expr.data)) {
        if (const auto it = env.action_values.find(ident->name); it != env.action_values.end()) {
            return it->second;
        }
        lowerer.Error(module_id, action_expr.span,
                      "Unknown ActionRef parameter '" + ident->name + "' in watch");
    }

    if (const auto *local_mut = std::get_if<LocalMutationExpr>(&action_expr.data)) {
        const std::uint32_t id =
            lowerer.RegisterLocalMutation(*local_mut, caller_scope, action_expr.span);
        return {ui::ReactiveWatchEventKind::LocalMutation, id};
    }

    if (const auto *call = std::get_if<CallExpr>(&action_expr.data)) {
        const std::uint32_t id = lowerer.RegisterActionCall(*call, caller_scope, action_expr.span);
        return {ui::ReactiveWatchEventKind::ActionCall, id};
    }

    lowerer.Error(module_id, action_expr.span,
                  "watch target must be 'actions.<name>(...)', local state mutation, or ActionRef");
}

void EmitBindingTargets(
    IrLowerer &lowerer, std::uint32_t beh_module, std::uint32_t node_id,
    ui::ReactiveTargetKind target_kind, const BehaviorAssignAst &assign,
    const ir::ReactiveExprDesc &value_expr, bool has_where, const ir::ReactiveExprDesc &where_expr,
    const std::array<ui::SignalDomainMask, ui::kMaxReactiveChannels> &channel_domains,
    std::size_t channel_count, std::vector<ir::ReactiveBindingDesc> &out_bindings)
{
    ui::SignalDomainMask full_domains = ResolveTransitiveDomains(
        lowerer.Ir().reactive_ops, value_expr, channel_domains, channel_count);
    if (has_where) {
        full_domains |= ResolveTransitiveDomains(lowerer.Ir().reactive_ops, where_expr,
                                                 channel_domains, channel_count);
    }

    if (assign.property == ui::kAxisLayoutScalePropName) {
        if (ui::HasSignalDomain(full_domains, ui::SignalDomain::Live)) {
            lowerer.Error(beh_module, assign.span,
                          "CycleError: layout-affecting reactive property 'layoutMainScale' "
                          "cannot depend on Live layout geometry signals");
        }
        out_bindings.push_back({target_kind, ui::ReactivePropKind::AxisLayoutScale,
                                ir::PropId::ScaleX, value_expr, has_where, where_expr});
        return;
    }

    std::vector<ir::PropId> pids;
    ExpandPropShorthand(assign.property, pids);
    if (pids.empty()) {
        lowerer.Error(beh_module, assign.span,
                      "Unknown reactive target property '" + assign.property + "'");
    }

    for (const ir::PropId pid : pids) {
        const auto *pdesc = DescribeProp(pid);
        const auto &meta = ui::MetaOf(pid);
        if (!pdesc || pdesc->type != ir::ValueType::Number ||
            !meta.Has(ui::PropFlags::SceneBound)) {
            lowerer.Error(beh_module, assign.span,
                          "Reactive target property '" + assign.property +
                              "' must be a numeric Scene-bound property");
        }
        if (ui::ReactivePropAffectsLayout(ui::ReactivePropKind::DslProperty, pid) &&
            ui::HasSignalDomain(full_domains, ui::SignalDomain::Live)) {
            lowerer.Error(beh_module, assign.span,
                          "CycleError: layout-affecting reactive property '" + assign.property +
                              "' cannot depend on Live layout geometry signals");
        }
        if (target_kind == ui::ReactiveTargetKind::Self &&
            meta.Has(ui::PropFlags::VisualOnlyTransform)) {
            lowerer.Ir().nodes[node_id].needs_presentation_scope = true;
        }
        out_bindings.push_back({target_kind, ui::ReactivePropKind::DslProperty, pid, value_expr,
                                has_where, where_expr});
    }
}

void FinalizeBehaviorDesc(IrLowerer &lowerer, std::uint32_t module_id, std::string_view name,
                          const BehaviorParamEnv &env, const std::vector<RefAlloc> &refs,
                          const std::vector<ir::ReactiveChannelDesc> &channels,
                          const std::vector<ir::ReactiveBindingDesc> &bindings,
                          const std::vector<ir::ReactiveWatchDesc> &watches, double pad_cross_neg,
                          double pad_cross_pos, double pad_main,
                          std::vector<ir::ReactiveBehaviorDesc> &out_behaviors)
{
    auto &ir = lowerer.Ir();
    const std::uint32_t param_start = static_cast<std::uint32_t>(ir.reactive_params.size());
    ir.reactive_params.insert(ir.reactive_params.end(), env.numeric_values.begin(),
                              env.numeric_values.end());

    const std::uint32_t ref_start = static_cast<std::uint32_t>(ir.reactive_ref_keys.size());
    for (const auto &ref : refs) {
        const std::uint32_t slot = static_cast<std::uint32_t>(ir.reactive_ref_keys.size());
        ir.reactive_ref_keys.push_back(static_cast<std::uint64_t>(ir::kInvalidIndex));
        lowerer.RegisterRefSlot(slot, module_id, ref.name, ref.span);
    }

    const std::uint32_t ch_start = static_cast<std::uint32_t>(ir.reactive_channels.size());
    ir.reactive_channels.insert(ir.reactive_channels.end(), channels.begin(), channels.end());

    const std::uint32_t bind_start = static_cast<std::uint32_t>(ir.reactive_bindings.size());
    ir.reactive_bindings.insert(ir.reactive_bindings.end(), bindings.begin(), bindings.end());

    const std::uint32_t watch_start = static_cast<std::uint32_t>(ir.reactive_watches.size());
    ir.reactive_watches.insert(ir.reactive_watches.end(), watches.begin(), watches.end());

    ir::ReactiveBehaviorDesc desc;
    desc.name = lowerer.InternString(name);
    desc.params = {param_start, static_cast<std::uint32_t>(env.numeric_values.size())};
    desc.ref_keys = {ref_start, static_cast<std::uint32_t>(refs.size())};
    desc.channels = {ch_start, static_cast<std::uint32_t>(channels.size())};
    desc.bindings = {bind_start, static_cast<std::uint32_t>(bindings.size())};
    desc.watches = {watch_start, static_cast<std::uint32_t>(watches.size())};
    desc.pad_cross_neg = pad_cross_neg;
    desc.pad_cross_pos = pad_cross_pos;
    desc.pad_main = pad_main;
    out_behaviors.push_back(desc);
}

} // namespace

void IrLowerer::LowerAttachedBehaviors(std::uint32_t node_id, const ElementNode &elem,
                                       const ControlDescriptor &ctrl, const EvalScope &scope)
{
    std::vector<ir::ReactiveBehaviorDesc> node_behaviors;
    node_behaviors.reserve(elem.attaches.size() + (elem.watches.empty() ? 0U : 1U));

    for (const auto &attach : elem.attaches) {
        std::uint32_t beh_module = scope.module_id;
        const BehaviorDecl *decl =
            ResolveBehavior(scope.module_id, attach.behavior_name, beh_module);
        if (!decl) {
            Error(scope.module_id, attach.span,
                  "Unknown reactive behavior '" + attach.behavior_name + "'");
        }

        if (!decl->target_kinds.empty()) {
            bool matched = false;
            for (const auto &kname : decl->target_kinds) {
                const ControlDescriptor *allowed = FindControl(kname);
                if (!allowed) {
                    Error(beh_module, decl->span,
                          "Unknown target control kind '" + kname + "' in behavior '" + decl->name +
                              "'");
                }
                if (allowed->kind == ctrl.kind) {
                    matched = true;
                }
            }
            if (!matched) {
                Error(scope.module_id, attach.span,
                      "Behavior '" + decl->name + "' cannot be attached to '" +
                          std::string(ctrl.name) + "'");
            }
        }

        for (const auto &arg : attach.args) {
            if (arg.name.empty()) {
                Error(scope.module_id, arg.span, "Behavior 'attach' arguments must be named");
            }
            bool known = false;
            for (const auto &param : decl->params) {
                if (param.name == arg.name) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                Error(scope.module_id, arg.span,
                      "Unknown parameter '" + arg.name + "' for behavior '" + decl->name + "'");
            }
        }

        BehaviorParamEnv env;
        EvalScope def_scope;
        def_scope.module_id = beh_module;
        def_scope.allow_global_state = false;

        for (const auto &param : decl->params) {
            std::uint32_t ignored_layout = ir::kInvalidIndex;
            const ir::ValueType ptype = ResolveTypeRef(beh_module, param.type, ignored_layout);

            const Expr *supplied = nullptr;
            for (const auto &arg : attach.args) {
                if (arg.name == param.name) {
                    if (supplied != nullptr) {
                        Error(scope.module_id, arg.span,
                              "Duplicate argument '" + param.name + "' in attach " + decl->name);
                    }
                    supplied = arg.value.get();
                }
            }

            const Expr *chosen = supplied ? supplied : param.default_value.get();
            const EvalScope &eval_scope = supplied ? scope : def_scope;
            if (!chosen) {
                Error(scope.module_id, attach.span,
                      "Missing required parameter '" + param.name + "' for behavior '" +
                          decl->name + "'");
            }

            const BoundExpr bound = CompileExpr(*chosen, eval_scope, ptype);
            if (!bound.is_static) {
                Error(eval_scope.module_id, chosen->span,
                      "Behavior parameter '" + param.name + "' must be a compile-time constant");
            }

            if (ptype == ir::ValueType::Number || ptype == ir::ValueType::Bool) {
                if (env.numeric_values.size() >= ui::kMaxReactiveParams) {
                    Error(beh_module, param.span,
                          "Behavior exceeds maximum numeric parameter count (16)");
                }
                const double val = ptype == ir::ValueType::Number
                                       ? bound.static_value.number_value
                                       : (bound.static_value.u32_a != 0U ? 1.0 : 0.0);
                if (!std::isfinite(val)) {
                    Error(eval_scope.module_id, chosen->span,
                          "Behavior numeric parameter '" + param.name + "' must be finite");
                }
                const auto slot = static_cast<std::uint16_t>(env.numeric_values.size());
                env.numeric_values.push_back(val);
                env.numeric_slots.emplace(param.name, slot);
            } else if (ptype == ir::ValueType::String) {
                env.string_values.emplace(
                    param.name,
                    std::string(ir_.String({bound.static_value.u32_a, bound.static_value.u32_b})));
            } else if (ptype == ir::ValueType::ActionRef) {
                const auto kind = bound.static_value.kind == ir::ValueKind::LocalMutation
                                      ? ui::ReactiveWatchEventKind::LocalMutation
                                      : ui::ReactiveWatchEventKind::ActionCall;
                env.action_values.emplace(param.name,
                                          ActionParamBinding{kind, bound.static_value.u32_a});
            } else {
                Error(beh_module, param.span,
                      "Unsupported behavior parameter type for '" + param.name +
                          "' (expected number, bool, string, or ActionRef)");
            }
        }

        double pad_cross_neg = 0.0;
        double pad_cross_pos = 0.0;
        double pad_main = 0.0;
        if (decl->hysteresis) {
            for (const auto &prop : decl->hysteresis->properties) {
                const auto field = FindHysteresisField(prop.name);
                if (!field) {
                    Error(beh_module, prop.span,
                          "Unknown hysteresis property '" + prop.name +
                              "' (expected crossNeg, crossPos, or main)");
                }
                const double val = EvalStaticBehaviorNumber(*this, beh_module, *prop.value, env);
                if (val < 0.0 || val > 256.0) {
                    Error(beh_module, prop.span,
                          "Hysteresis '" + prop.name + "' must be within [0, 256]");
                }
                if (*field == HysteresisField::CrossNeg) {
                    pad_cross_neg = val;
                } else if (*field == HysteresisField::CrossPos) {
                    pad_cross_pos = val;
                } else {
                    pad_main = val;
                }
            }
        }

        if (decl->channels.size() > ui::kMaxReactiveChannels) {
            Error(beh_module, decl->span, "Behavior exceeds maximum channel count (16)");
        }

        std::vector<RefAlloc> refs;
        std::unordered_map<std::string, std::uint16_t> visible_channels;
        std::array<ui::SignalDomainMask, ui::kMaxReactiveChannels> channel_domains{};
        std::vector<ir::ReactiveChannelDesc> channels;
        channels.reserve(decl->channels.size());
        const std::vector<LetEntry> empty_lets;

        for (std::size_t ci = 0; ci < decl->channels.size(); ++ci) {
            const auto &ch = decl->channels[ci];
            if (visible_channels.contains(ch.name)) {
                Error(beh_module, ch.span, "Duplicate channel '" + ch.name + "' in behavior");
            }

            const std::string motion_name =
                EvalStaticBehaviorString(*this, beh_module, *ch.motion_expr, env);
            if (motion_name.empty()) {
                Error(beh_module, ch.motion_expr->span,
                      "Channel '" + ch.name + "' requires a non-empty motion name");
            }

            double follow_ratio = 0.0;
            double follow_damping = 0.96;
            if (ch.is_follow) {
                follow_ratio =
                    ch.follow_ratio_expr
                        ? EvalStaticBehaviorNumber(*this, beh_module, *ch.follow_ratio_expr, env)
                        : 0.30;
                follow_damping =
                    ch.follow_damping_expr
                        ? EvalStaticBehaviorNumber(*this, beh_module, *ch.follow_damping_expr, env)
                        : 0.96;
                if (follow_ratio <= 0.0 || follow_ratio > 2.0) {
                    Error(beh_module, ch.span, "follow() 'ratio' must be within (0, 2]");
                }
                if (follow_damping < 0.2 || follow_damping > 2.0) {
                    Error(beh_module, ch.span, "follow() 'damping' must be within [0.2, 2.0]");
                }
            }

            ReactiveExprCompiler expr_compiler(*this, beh_module, env, visible_channels, empty_lets,
                                               {}, refs);
            const ir::ReactiveExprDesc target_expr = expr_compiler.Compile(*ch.target_expr);
            ui::SignalDomainMask dom =
                ResolveTransitiveDomains(ir_.reactive_ops, target_expr, channel_domains, ci);

            bool has_snap = false;
            ir::ReactiveExprDesc snap_expr{};
            if (ch.snap_on_enter_expr) {
                has_snap = true;
                snap_expr = expr_compiler.Compile(*ch.snap_on_enter_expr);
                dom |= ResolveTransitiveDomains(ir_.reactive_ops, snap_expr, channel_domains, ci);
            }

            channel_domains[ci] = dom;
            visible_channels.emplace(ch.name, static_cast<std::uint16_t>(ci));
            channels.push_back({InternString(ch.name), target_expr, InternString(motion_name),
                                follow_ratio, follow_damping, has_snap, snap_expr});
        }

        std::vector<LetEntry> behavior_lets;
        behavior_lets.reserve(decl->lets.size());
        for (const auto &l : decl->lets) {
            behavior_lets.push_back({l.name, l.value.get(), l.span});
        }

        std::vector<ir::ReactiveBindingDesc> bindings;
        ReactiveExprCompiler self_compiler(*this, beh_module, env, visible_channels, behavior_lets,
                                           {}, refs);
        for (const auto &assign : decl->assigns) {
            if (assign.target_var != ui::kSelfScopeName) {
                Error(beh_module, assign.span,
                      "Behavior-level assignment must target 'self.<property>'");
            }
            const ir::ReactiveExprDesc value_expr = self_compiler.Compile(*assign.value);
            EmitBindingTargets(*this, beh_module, node_id, ui::ReactiveTargetKind::Self, assign,
                               value_expr, false, {}, channel_domains, channels.size(), bindings);
        }

        for (const auto &block : decl->child_blocks) {
            std::vector<LetEntry> child_lets = behavior_lets;
            for (const auto &l : block.lets) {
                child_lets.push_back({l.name, l.value.get(), l.span});
            }
            ReactiveExprCompiler child_compiler(*this, beh_module, env, visible_channels,
                                                child_lets, block.child_var, refs);

            bool has_where = false;
            ir::ReactiveExprDesc where_expr{};
            if (block.where_expr) {
                has_where = true;
                where_expr = child_compiler.Compile(*block.where_expr);
            }

            for (const auto &assign : block.assigns) {
                if (assign.target_var != block.child_var) {
                    Error(beh_module, assign.span,
                          "Assignment inside 'for " + block.child_var +
                              " in self.children' must target '" + block.child_var +
                              ".<property>'");
                }
                const ir::ReactiveExprDesc value_expr = child_compiler.Compile(*assign.value);
                EmitBindingTargets(*this, beh_module, node_id, ui::ReactiveTargetKind::Child,
                                   assign, value_expr, has_where, where_expr, channel_domains,
                                   channels.size(), bindings);
            }
        }

        std::vector<ir::ReactiveWatchDesc> watches;
        watches.reserve(decl->watches.size());
        for (const auto &w : decl->watches) {
            const ir::ReactiveExprDesc cond_expr = self_compiler.Compile(*w.condition);
            const ActionParamBinding action =
                CompileWatchAction(*this, beh_module, *w.action, scope, env);
            watches.push_back({cond_expr, action.kind, action.target_id});
        }

        FinalizeBehaviorDesc(*this, beh_module, decl->name, env, refs, channels, bindings, watches,
                             pad_cross_neg, pad_cross_pos, pad_main, node_behaviors);
    }

    if (!elem.watches.empty()) {
        const BehaviorParamEnv empty_env;
        const std::unordered_map<std::string, std::uint16_t> empty_channels;
        const std::vector<LetEntry> empty_lets;
        std::vector<RefAlloc> refs;
        ReactiveExprCompiler watch_compiler(*this, scope.module_id, empty_env, empty_channels,
                                            empty_lets, {}, refs);

        std::vector<ir::ReactiveWatchDesc> watches;
        watches.reserve(elem.watches.size());
        for (const auto &w : elem.watches) {
            const ir::ReactiveExprDesc cond_expr = watch_compiler.Compile(*w.condition);
            const ActionParamBinding action =
                CompileWatchAction(*this, scope.module_id, *w.action, scope, empty_env);
            watches.push_back({cond_expr, action.kind, action.target_id});
        }

        FinalizeBehaviorDesc(*this, scope.module_id, "<watch>", empty_env, refs, {}, {}, watches,
                             0.0, 0.0, 0.0, node_behaviors);
    }

    if (node_behaviors.size() > ui::kMaxReactiveBehaviorsPerNode) {
        const auto err_span =
            !elem.attaches.empty() ? elem.attaches.front().span : elem.watches.front().span;
        Error(scope.module_id, err_span,
              "Element exceeds maximum attached reactive behaviors (16)");
    }

    const std::uint32_t beh_start = static_cast<std::uint32_t>(ir_.reactive_behaviors.size());
    ir_.reactive_behaviors.insert(ir_.reactive_behaviors.end(), node_behaviors.begin(),
                                  node_behaviors.end());
    ir_.nodes[node_id].behaviors = {beh_start, static_cast<std::uint32_t>(node_behaviors.size())};
}

} // namespace prism::lumen
