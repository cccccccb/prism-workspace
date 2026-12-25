#include "reactive_vm.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace prism::runtime {
namespace {

constexpr double kZeroEps = 1e-12;

double Sanitize(double v) noexcept
{
    return std::isfinite(v) ? v : 0.0;
}

double EvalMathFn(ReactiveMathFn fn, const double *args, std::size_t argc) noexcept
{
    switch (fn) {
    case ReactiveMathFn::Min:
        return argc >= 2U ? std::min(args[0], args[1]) : 0.0;
    case ReactiveMathFn::Max:
        return argc >= 2U ? std::max(args[0], args[1]) : 0.0;
    case ReactiveMathFn::Clamp:
        if (argc < 3U) {
            return 0.0;
        }
        return std::clamp(args[0], std::min(args[1], args[2]), std::max(args[1], args[2]));
    case ReactiveMathFn::Abs:
        return argc >= 1U ? std::abs(args[0]) : 0.0;
    case ReactiveMathFn::Round:
        return argc >= 1U ? std::round(args[0]) : 0.0;
    case ReactiveMathFn::Floor:
        return argc >= 1U ? std::floor(args[0]) : 0.0;
    case ReactiveMathFn::Ceil:
        return argc >= 1U ? std::ceil(args[0]) : 0.0;
    case ReactiveMathFn::Sin:
        return argc >= 1U ? Sanitize(std::sin(args[0])) : 0.0;
    case ReactiveMathFn::Cos:
        return argc >= 1U ? Sanitize(std::cos(args[0])) : 0.0;
    case ReactiveMathFn::Tan:
        return argc >= 1U ? Sanitize(std::tan(args[0])) : 0.0;
    case ReactiveMathFn::Sqrt:
        return argc >= 1U && args[0] > 0.0 ? Sanitize(std::sqrt(args[0])) : 0.0;
    case ReactiveMathFn::Pow:
        return argc >= 2U ? Sanitize(std::pow(args[0], args[1])) : 0.0;
    case ReactiveMathFn::Exp:
        return argc >= 1U ? Sanitize(std::exp(std::clamp(args[0], -64.0, 64.0))) : 0.0;
    case ReactiveMathFn::Lerp:
        return argc >= 3U ? Sanitize(std::lerp(args[0], args[1], args[2])) : 0.0;
    case ReactiveMathFn::Smoothstep: {
        if (argc < 3U) {
            return 0.0;
        }
        const double span = args[1] - args[0];
        if (std::abs(span) <= kZeroEps) {
            return args[2] < args[0] ? 0.0 : 1.0;
        }
        const double t = std::clamp((args[2] - args[0]) / span, 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }
    case ReactiveMathFn::Remap: {
        if (argc < 5U) {
            return 0.0;
        }
        const double span = args[2] - args[1];
        if (std::abs(span) <= kZeroEps) {
            return args[3];
        }
        return Sanitize(std::lerp(args[3], args[4], (args[0] - args[1]) / span));
    }
    case ReactiveMathFn::Sign:
        if (argc < 1U) {
            return 0.0;
        }
        return args[0] > 0.0 ? 1.0 : (args[0] < 0.0 ? -1.0 : 0.0);
    case ReactiveMathFn::Count:
        return 0.0;
    }
    return 0.0;
}

std::uint8_t ExpectedMathArity(ReactiveMathFn fn) noexcept
{
    switch (fn) {
    case ReactiveMathFn::Abs:
    case ReactiveMathFn::Round:
    case ReactiveMathFn::Floor:
    case ReactiveMathFn::Ceil:
    case ReactiveMathFn::Sin:
    case ReactiveMathFn::Cos:
    case ReactiveMathFn::Tan:
    case ReactiveMathFn::Sqrt:
    case ReactiveMathFn::Exp:
    case ReactiveMathFn::Sign:
        return 1U;
    case ReactiveMathFn::Min:
    case ReactiveMathFn::Max:
    case ReactiveMathFn::Pow:
        return 2U;
    case ReactiveMathFn::Clamp:
    case ReactiveMathFn::Lerp:
    case ReactiveMathFn::Smoothstep:
        return 3U;
    case ReactiveMathFn::Remap:
        return 5U;
    case ReactiveMathFn::Count:
        return 0U;
    }
    return 0U;
}

const SignalFrame *ResolveScopeFrame(SignalScope scope, const ReactiveEvalContext &ctx) noexcept
{
    switch (scope) {
    case SignalScope::Self:
        return ctx.self;
    case SignalScope::Parent:
        return ctx.parent;
    case SignalScope::Child:
        return ctx.child;
    case SignalScope::Ref:
        return nullptr;
    }
    return nullptr;
}

bool FailValidation(std::string *out_error, std::string message)
{
    if (out_error) {
        *out_error = std::move(message);
    }
    return false;
}

SignalDomainMask
ResolveTransitiveDomains(const ReactiveExpr &expr, SignalDomainMask direct,
                         const std::array<SignalDomainMask, kMaxReactiveChannels> &channel_domains,
                         std::size_t channel_count) noexcept
{
    SignalDomainMask full = direct;
    for (const auto &op : expr.ops) {
        if (op.opcode == ReactiveOpCode::LoadChannel && op.arg_a < channel_count) {
            full |= channel_domains[op.arg_a];
        }
    }
    return full;
}

} // namespace

double EvaluateReactiveExpr(const ReactiveExpr &expr, const ReactiveEvalContext &ctx) noexcept
{
    if (expr.ops.empty() || expr.ops.size() > kMaxReactiveOps) {
        return 0.0;
    }

    std::array<double, kMaxReactiveStack> stack{};
    std::array<double, kMaxReactiveLocals> locals{};
    std::size_t sp = 0U;

    for (const auto &op : expr.ops) {
        switch (op.opcode) {
        case ReactiveOpCode::PushConst:
            if (sp >= kMaxReactiveStack) {
                return 0.0;
            }
            stack[sp++] = Sanitize(op.imm);
            break;

        case ReactiveOpCode::LoadSignal: {
            if (sp >= kMaxReactiveStack) {
                return 0.0;
            }
            const auto *frame = ResolveScopeFrame(static_cast<SignalScope>(op.arg_a), ctx);
            const auto kind = static_cast<SignalKind>(op.arg_b);
            stack[sp++] = frame ? Sanitize(frame->Get(kind)) : 0.0;
            break;
        }

        case ReactiveOpCode::LoadRefSignal: {
            if (sp >= kMaxReactiveStack) {
                return 0.0;
            }
            const double val =
                op.arg_a < ctx.refs.size()
                    ? Sanitize(ctx.refs[op.arg_a].Get(static_cast<SignalKind>(op.arg_b)))
                    : 0.0;
            stack[sp++] = val;
            break;
        }

        case ReactiveOpCode::LoadChannel:
            if (sp >= kMaxReactiveStack) {
                return 0.0;
            }
            stack[sp++] = op.arg_a < ctx.channels.size() ? Sanitize(ctx.channels[op.arg_a]) : 0.0;
            break;

        case ReactiveOpCode::LoadParam:
            if (sp >= kMaxReactiveStack) {
                return 0.0;
            }
            stack[sp++] = op.arg_a < ctx.params.size() ? Sanitize(ctx.params[op.arg_a]) : 0.0;
            break;

        case ReactiveOpCode::LoadLocal:
            if (sp >= kMaxReactiveStack) {
                return 0.0;
            }
            stack[sp++] = op.arg_a < kMaxReactiveLocals ? locals[op.arg_a] : 0.0;
            break;

        case ReactiveOpCode::StoreLocal:
            if (sp == 0U) {
                return 0.0;
            }
            if (op.arg_a < kMaxReactiveLocals) {
                locals[op.arg_a] = stack[sp - 1U];
            }
            --sp;
            break;

        case ReactiveOpCode::Add:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = Sanitize(stack[sp - 2U] + stack[sp - 1U]);
            --sp;
            break;

        case ReactiveOpCode::Sub:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = Sanitize(stack[sp - 2U] - stack[sp - 1U]);
            --sp;
            break;

        case ReactiveOpCode::Mul:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = Sanitize(stack[sp - 2U] * stack[sp - 1U]);
            --sp;
            break;

        case ReactiveOpCode::Div:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = std::abs(stack[sp - 1U]) > kZeroEps
                                 ? Sanitize(stack[sp - 2U] / stack[sp - 1U])
                                 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Mod:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = std::abs(stack[sp - 1U]) > kZeroEps
                                 ? Sanitize(std::fmod(stack[sp - 2U], stack[sp - 1U]))
                                 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Neg:
            if (sp < 1U) {
                return 0.0;
            }
            stack[sp - 1U] = Sanitize(-stack[sp - 1U]);
            break;

        case ReactiveOpCode::Not:
            if (sp < 1U) {
                return 0.0;
            }
            stack[sp - 1U] = (stack[sp - 1U] == 0.0) ? 1.0 : 0.0;
            break;

        case ReactiveOpCode::Lt:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (stack[sp - 2U] < stack[sp - 1U]) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Le:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (stack[sp - 2U] <= stack[sp - 1U]) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Gt:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (stack[sp - 2U] > stack[sp - 1U]) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Ge:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (stack[sp - 2U] >= stack[sp - 1U]) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Eq:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (std::abs(stack[sp - 2U] - stack[sp - 1U]) <= kZeroEps) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Ne:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (std::abs(stack[sp - 2U] - stack[sp - 1U]) > kZeroEps) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::And:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (stack[sp - 2U] != 0.0 && stack[sp - 1U] != 0.0) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Or:
            if (sp < 2U) {
                return 0.0;
            }
            stack[sp - 2U] = (stack[sp - 2U] != 0.0 || stack[sp - 1U] != 0.0) ? 1.0 : 0.0;
            --sp;
            break;

        case ReactiveOpCode::Select:
            if (sp < 3U) {
                return 0.0;
            }
            stack[sp - 3U] = (stack[sp - 3U] != 0.0) ? stack[sp - 2U] : stack[sp - 1U];
            sp -= 2U;
            break;

        case ReactiveOpCode::CallMath: {
            const std::size_t argc = op.arg_b;
            if (argc == 0U || sp < argc) {
                return 0.0;
            }
            const double res =
                EvalMathFn(static_cast<ReactiveMathFn>(op.arg_a), &stack[sp - argc], argc);
            stack[sp - argc] = res;
            sp -= (argc - 1U);
            break;
        }
        }
    }

    return sp > 0U ? Sanitize(stack[sp - 1U]) : 0.0;
}

bool ValidateReactiveExpr(const ReactiveExpr &expr, std::size_t channel_count,
                          std::size_t param_count, std::size_t ref_count,
                          SignalDomainMask *out_domains, std::string *out_error)
{
    if (expr.ops.empty() || expr.ops.size() > kMaxReactiveOps) {
        return FailValidation(out_error, "Reactive expression op count out of bounds");
    }
    if (expr.local_count > kMaxReactiveLocals) {
        return FailValidation(out_error, "Reactive expression local count exceeds limit");
    }

    int sp = 0;
    int max_sp = 0;
    SignalDomainMask domains = 0U;

    for (const auto &op : expr.ops) {
        switch (op.opcode) {
        case ReactiveOpCode::PushConst:
            if (!std::isfinite(op.imm)) {
                return FailValidation(out_error, "Non-finite constant in reactive expression");
            }
            ++sp;
            break;
        case ReactiveOpCode::LoadSignal: {
            if (op.arg_a > static_cast<std::uint16_t>(SignalScope::Child) ||
                op.arg_b >= kSignalKindCount) {
                return FailValidation(out_error, "Invalid signal scope or kind");
            }
            domains |= SignalDomainBit(SignalDomainOf(static_cast<SignalKind>(op.arg_b)));
            ++sp;
            break;
        }
        case ReactiveOpCode::LoadRefSignal: {
            if (op.arg_a >= ref_count || op.arg_b >= kSignalKindCount) {
                return FailValidation(out_error, "Invalid ref signal slot or kind");
            }
            domains |= SignalDomainBit(SignalDomainOf(static_cast<SignalKind>(op.arg_b)));
            ++sp;
            break;
        }
        case ReactiveOpCode::LoadChannel:
            if (op.arg_a >= channel_count) {
                return FailValidation(out_error, "Reactive channel index out of bounds");
            }
            domains |= SignalDomainBit(SignalDomain::Channel);
            ++sp;
            break;
        case ReactiveOpCode::LoadParam:
            if (op.arg_a >= param_count) {
                return FailValidation(out_error, "Reactive parameter index out of bounds");
            }
            domains |= SignalDomainBit(SignalDomain::Param);
            ++sp;
            break;
        case ReactiveOpCode::LoadLocal:
            if (op.arg_a >= kMaxReactiveLocals) {
                return FailValidation(out_error, "Reactive local index out of bounds");
            }
            ++sp;
            break;
        case ReactiveOpCode::StoreLocal:
            if (op.arg_a >= kMaxReactiveLocals || sp < 1) {
                return FailValidation(out_error, "Invalid reactive StoreLocal");
            }
            --sp;
            break;
        case ReactiveOpCode::Neg:
        case ReactiveOpCode::Not:
            if (sp < 1) {
                return FailValidation(out_error, "Reactive VM stack underflow on unary op");
            }
            break;
        case ReactiveOpCode::Add:
        case ReactiveOpCode::Sub:
        case ReactiveOpCode::Mul:
        case ReactiveOpCode::Div:
        case ReactiveOpCode::Mod:
        case ReactiveOpCode::Lt:
        case ReactiveOpCode::Le:
        case ReactiveOpCode::Gt:
        case ReactiveOpCode::Ge:
        case ReactiveOpCode::Eq:
        case ReactiveOpCode::Ne:
        case ReactiveOpCode::And:
        case ReactiveOpCode::Or:
            if (sp < 2) {
                return FailValidation(out_error, "Reactive VM stack underflow on binary op");
            }
            --sp;
            break;
        case ReactiveOpCode::Select:
            if (sp < 3) {
                return FailValidation(out_error, "Reactive VM stack underflow on Select");
            }
            sp -= 2;
            break;
        case ReactiveOpCode::CallMath: {
            if (op.arg_a >= static_cast<std::uint16_t>(ReactiveMathFn::Count)) {
                return FailValidation(out_error, "Unknown reactive math function");
            }
            const auto expected = ExpectedMathArity(static_cast<ReactiveMathFn>(op.arg_a));
            if (op.arg_b != expected || sp < static_cast<int>(expected)) {
                return FailValidation(out_error, "Reactive math function arity/stack mismatch");
            }
            sp -= static_cast<int>(expected) - 1;
            break;
        }
        }
        if (sp > static_cast<int>(kMaxReactiveStack)) {
            return FailValidation(out_error, "Reactive VM stack overflow");
        }
        max_sp = std::max(max_sp, sp);
    }

    if (sp != 1) {
        return FailValidation(out_error, "Reactive expression must leave exactly 1 value on stack");
    }
    if (out_domains) {
        *out_domains = domains;
    }
    (void)max_sp;
    return true;
}

bool ValidateReactiveBehavior(const ReactiveBehaviorSpec &spec, std::string *out_error)
{
    if (spec.channels.size() > kMaxReactiveChannels) {
        return FailValidation(out_error, "Behavior exceeds maximum channel count");
    }
    if (spec.params.size() > kMaxReactiveParams) {
        return FailValidation(out_error, "Behavior exceeds maximum parameter count");
    }
    if (spec.ref_source_keys.size() > kMaxReactiveRefs) {
        return FailValidation(out_error, "Behavior exceeds maximum ref count");
    }

    std::array<SignalDomainMask, kMaxReactiveChannels> channel_domains{};
    for (std::size_t i = 0; i < spec.channels.size(); ++i) {
        const auto &ch = spec.channels[i];
        if (ch.motion.empty()) {
            return FailValidation(out_error, "Reactive channel requires an explicit motion name");
        }
        SignalDomainMask domains = 0U;
        // Channels may only reference earlier channels (DAG topological order; prevents cycles).
        if (!ValidateReactiveExpr(ch.target_expr, i, spec.params.size(),
                                  spec.ref_source_keys.size(), &domains, out_error)) {
            return false;
        }
        for (const auto &op : ch.target_expr.ops) {
            if (op.opcode == ReactiveOpCode::LoadChannel && op.arg_a < i) {
                domains |= channel_domains[op.arg_a];
            }
        }
        if (ch.snap_on_rising_expr) {
            SignalDomainMask snap_domains = 0U;
            if (!ValidateReactiveExpr(*ch.snap_on_rising_expr, i, spec.params.size(),
                                      spec.ref_source_keys.size(), &snap_domains, out_error)) {
                return false;
            }
            domains |= snap_domains;
        }
        channel_domains[i] = domains;
    }

    for (const auto &binding : spec.bindings) {
        SignalDomainMask domains = 0U;
        if (!ValidateReactiveExpr(binding.value_expr, spec.channels.size(), spec.params.size(),
                                  spec.ref_source_keys.size(), &domains, out_error)) {
            return false;
        }
        SignalDomainMask full = ResolveTransitiveDomains(binding.value_expr, domains,
                                                         channel_domains, spec.channels.size());
        if (binding.where_expr) {
            SignalDomainMask wdomains = 0U;
            if (!ValidateReactiveExpr(*binding.where_expr, spec.channels.size(), spec.params.size(),
                                      spec.ref_source_keys.size(), &wdomains, out_error)) {
                return false;
            }
            full |= ResolveTransitiveDomains(*binding.where_expr, wdomains, channel_domains,
                                             spec.channels.size());
        }
        if (binding.target_prop.AffectsLayout() && HasSignalDomain(full, SignalDomain::Live)) {
            return FailValidation(
                out_error,
                "Layout-affecting reactive property cannot depend on Live layout geometry signals");
        }
    }

    for (const auto &watch : spec.watches) {
        if (!ValidateReactiveExpr(watch.condition_expr, spec.channels.size(), spec.params.size(),
                                  spec.ref_source_keys.size(), nullptr, out_error)) {
            return false;
        }
    }

    return true;
}

} // namespace prism::runtime
