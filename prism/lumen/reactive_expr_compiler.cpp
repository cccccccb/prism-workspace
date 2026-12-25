#include "reactive_expr_compiler_p.hpp"

#include "prism/compiler/error.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>
#include <variant>

namespace prism::lumen::detail {

namespace {

constexpr std::array<std::pair<BinaryOp, ui::ReactiveOpCode>, 13> kBinaryOpMap = {{
    {BinaryOp::Add, ui::ReactiveOpCode::Add},
    {BinaryOp::Sub, ui::ReactiveOpCode::Sub},
    {BinaryOp::Mul, ui::ReactiveOpCode::Mul},
    {BinaryOp::Div, ui::ReactiveOpCode::Div},
    {BinaryOp::Mod, ui::ReactiveOpCode::Mod},
    {BinaryOp::Lt, ui::ReactiveOpCode::Lt},
    {BinaryOp::Le, ui::ReactiveOpCode::Le},
    {BinaryOp::Gt, ui::ReactiveOpCode::Gt},
    {BinaryOp::Ge, ui::ReactiveOpCode::Ge},
    {BinaryOp::Eq, ui::ReactiveOpCode::Eq},
    {BinaryOp::Ne, ui::ReactiveOpCode::Ne},
    {BinaryOp::And, ui::ReactiveOpCode::And},
    {BinaryOp::Or, ui::ReactiveOpCode::Or},
}};

std::optional<ui::ReactiveOpCode> MapBinaryOp(BinaryOp op) noexcept
{
    for (const auto &[src, dst] : kBinaryOpMap) {
        if (src == op) {
            return dst;
        }
    }
    return std::nullopt;
}

struct ParsedSignalAccess {
    ui::SignalScope scope{ui::SignalScope::Self};
    ui::SignalKind kind{ui::SignalKind::PointerInside};
    std::string ref_name;
    compiler::SourceSpan ref_span{};
};

std::optional<ParsedSignalAccess>
TryParseSignalAccess(const IrLowerer &lowerer, std::uint32_t module_id, const MemberExpr &member,
                     compiler::SourceSpan span, const BehaviorParamEnv &env,
                     std::string_view child_var)
{
    std::string path = member.member;
    const Expr *root = member.object.get();

    if (const auto *inner_member = std::get_if<MemberExpr>(&root->data)) {
        path = inner_member->member + "." + path;
        root = inner_member->object.get();
    }

    const auto kind = ui::FindSignalKind(path);
    if (!kind) {
        return std::nullopt;
    }

    if (const auto *ident = std::get_if<IdentExpr>(&root->data)) {
        if (ident->name == ui::kSelfScopeName) {
            return ParsedSignalAccess{ui::SignalScope::Self, *kind, {}, span};
        }
        if (ident->name == ui::kParentScopeName) {
            return ParsedSignalAccess{ui::SignalScope::Parent, *kind, {}, span};
        }
        if (!child_var.empty() && ident->name == child_var) {
            return ParsedSignalAccess{ui::SignalScope::Child, *kind, {}, span};
        }
        return std::nullopt;
    }

    if (const auto *call = std::get_if<CallExpr>(&root->data)) {
        const auto *callee = std::get_if<IdentExpr>(&call->callee->data);
        if (!callee || callee->name != ui::kRefScopeName) {
            return std::nullopt;
        }
        if (call->args.size() != 1U) {
            lowerer.Error(module_id, root->span, "ref(...) requires exactly 1 target name");
        }
        const std::string target =
            EvalStaticBehaviorString(lowerer, module_id, *call->args[0], env);
        if (target.empty()) {
            lowerer.Error(module_id, call->args[0]->span, "ref(...) target name cannot be empty");
        }
        return ParsedSignalAccess{ui::SignalScope::Ref, *kind, target, call->args[0]->span};
    }

    return std::nullopt;
}

} // namespace

double EvalStaticBehaviorNumber(const IrLowerer &lowerer, std::uint32_t module_id, const Expr &expr,
                                const BehaviorParamEnv &env)
{
    if (const auto *lit = std::get_if<LiteralExpr>(&expr.data)) {
        if (const auto *num = std::get_if<double>(&lit->value)) {
            if (!std::isfinite(*num)) {
                lowerer.Error(module_id, expr.span, "Non-finite numeric constant in behavior");
            }
            return *num;
        }
        if (const auto *b = std::get_if<bool>(&lit->value)) {
            return *b ? 1.0 : 0.0;
        }
    }

    if (const auto *ident = std::get_if<IdentExpr>(&expr.data)) {
        if (const auto it = env.numeric_slots.find(ident->name); it != env.numeric_slots.end()) {
            return env.numeric_values[it->second];
        }
        if (const auto constant = ui::FindMathConstant(ident->name)) {
            return *constant;
        }
        if (const auto cit = lowerer.Consts().find(ident->name); cit != lowerer.Consts().end()) {
            if (cit->second.static_value.kind == ir::ValueKind::Number) {
                return cit->second.static_value.number_value;
            }
        }
        lowerer.Error(module_id, expr.span,
                      "Expected compile-time numeric constant or parameter, got '" + ident->name +
                          "'");
    }

    if (const auto *unary = std::get_if<UnaryExpr>(&expr.data)) {
        const double v = EvalStaticBehaviorNumber(lowerer, module_id, *unary->operand, env);
        if (unary->op == UnaryOp::Neg) {
            return -v;
        }
        return v == 0.0 ? 1.0 : 0.0;
    }

    if (const auto *bin = std::get_if<BinaryExpr>(&expr.data)) {
        const double a = EvalStaticBehaviorNumber(lowerer, module_id, *bin->lhs, env);
        const double b = EvalStaticBehaviorNumber(lowerer, module_id, *bin->rhs, env);
        double out = 0.0;
        switch (bin->op) {
        case BinaryOp::Add:
            out = a + b;
            break;
        case BinaryOp::Sub:
            out = a - b;
            break;
        case BinaryOp::Mul:
            out = a * b;
            break;
        case BinaryOp::Div:
            out = std::abs(b) > 1e-12 ? (a / b) : 0.0;
            break;
        default:
            lowerer.Error(module_id, expr.span,
                          "Unsupported operator in compile-time behavior numeric option");
        }
        if (!std::isfinite(out)) {
            lowerer.Error(module_id, expr.span, "Non-finite compile-time behavior numeric option");
        }
        return out;
    }

    lowerer.Error(module_id, expr.span,
                  "Expected compile-time numeric expression in behavior option");
}

std::string EvalStaticBehaviorString(const IrLowerer &lowerer, std::uint32_t module_id,
                                     const Expr &expr, const BehaviorParamEnv &env)
{
    if (const auto *lit = std::get_if<LiteralExpr>(&expr.data)) {
        if (const auto *str = std::get_if<std::string>(&lit->value)) {
            return *str;
        }
    }
    if (const auto *ident = std::get_if<IdentExpr>(&expr.data)) {
        if (const auto it = env.string_values.find(ident->name); it != env.string_values.end()) {
            return it->second;
        }
        if (const auto cit = lowerer.Consts().find(ident->name); cit != lowerer.Consts().end()) {
            if (cit->second.static_value.kind == ir::ValueKind::String) {
                return std::string(lowerer.Ir().String(
                    {cit->second.static_value.u32_a, cit->second.static_value.u32_b}));
            }
        }
    }
    lowerer.Error(module_id, expr.span, "Expected string literal or string parameter in behavior");
}

ui::SignalDomainMask ResolveTransitiveDomains(
    const std::vector<ir::ReactiveOpDesc> &ops_pool, const ir::ReactiveExprDesc &expr,
    const std::array<ui::SignalDomainMask, ui::kMaxReactiveChannels> &channel_domains,
    std::size_t channel_count) noexcept
{
    ui::SignalDomainMask full = expr.domains;
    for (std::uint32_t i = 0; i < expr.ops.count; ++i) {
        const auto &op = ops_pool[expr.ops.offset + i];
        if (op.opcode == ui::ReactiveOpCode::LoadChannel && op.arg_a < channel_count) {
            full |= channel_domains[op.arg_a];
        }
    }
    return full;
}

ReactiveExprCompiler::ReactiveExprCompiler(
    IrLowerer &lowerer, std::uint32_t module_id, const BehaviorParamEnv &env,
    const std::unordered_map<std::string, std::uint16_t> &channels,
    const std::vector<LetEntry> &lets, std::string_view child_var, std::vector<RefAlloc> &refs)
    : lowerer_(lowerer), module_id_(module_id), env_(env), channels_(channels), lets_(lets),
      child_var_(child_var), refs_(refs)
{
}

ir::ReactiveExprDesc ReactiveExprCompiler::Compile(const Expr &root_expr)
{
    std::vector<bool> needed_lets(lets_.size(), false);
    CollectReferencedLets(root_expr, lets_.size(), needed_lets);

    std::vector<std::optional<std::uint16_t>> let_slots(lets_.size(), std::nullopt);
    std::uint16_t local_count = 0U;
    for (std::size_t i = 0; i < lets_.size(); ++i) {
        if (!needed_lets[i]) {
            continue;
        }
        if (local_count >= ui::kMaxReactiveLocals) {
            lowerer_.Error(module_id_, lets_[i].span,
                           "Reactive expression exceeds maximum local variable count (16)");
        }
        let_slots[i] = local_count++;
    }

    ops_.clear();
    stack_depth_ = 0;
    max_stack_ = 0;
    domains_ = 0U;

    for (std::size_t i = 0; i < lets_.size(); ++i) {
        if (!let_slots[i]) {
            continue;
        }
        EmitExpr(*lets_[i].value, i, let_slots);
        PushOp({ui::ReactiveOpCode::StoreLocal, *let_slots[i], 0U, 0.0}, -1, lets_[i].span);
    }

    EmitExpr(root_expr, lets_.size(), let_slots);

    if (ops_.empty() || ops_.size() > ui::kMaxReactiveOps) {
        lowerer_.Error(module_id_, root_expr.span,
                       "Reactive expression exceeds compile-time op budget (64)");
    }
    if (stack_depth_ != 1) {
        lowerer_.Error(module_id_, root_expr.span, "Internal reactive expression stack imbalance");
    }

    const std::uint32_t offset = static_cast<std::uint32_t>(lowerer_.Ir().reactive_ops.size());
    lowerer_.Ir().reactive_ops.insert(lowerer_.Ir().reactive_ops.end(), ops_.begin(), ops_.end());

    ir::ReactiveExprDesc desc;
    desc.ops = {offset, static_cast<std::uint32_t>(ops_.size())};
    desc.max_stack = static_cast<std::uint16_t>(max_stack_);
    desc.local_count = static_cast<std::uint8_t>(local_count);
    desc.domains = domains_;
    return desc;
}

std::optional<std::size_t> ReactiveExprCompiler::FindLetBefore(std::string_view name,
                                                               std::size_t limit) const
{
    for (std::size_t i = limit; i > 0; --i) {
        if (lets_[i - 1U].name == name) {
            return i - 1U;
        }
    }
    return std::nullopt;
}

void ReactiveExprCompiler::CollectReferencedLets(const Expr &expr, std::size_t visible_limit,
                                                 std::vector<bool> &needed) const
{
    if (const auto *ident = std::get_if<IdentExpr>(&expr.data)) {
        if (const auto idx = FindLetBefore(ident->name, visible_limit)) {
            if (!needed[*idx]) {
                needed[*idx] = true;
                CollectReferencedLets(*lets_[*idx].value, *idx, needed);
            }
        }
        return;
    }
    if (const auto *unary = std::get_if<UnaryExpr>(&expr.data)) {
        CollectReferencedLets(*unary->operand, visible_limit, needed);
        return;
    }
    if (const auto *bin = std::get_if<BinaryExpr>(&expr.data)) {
        CollectReferencedLets(*bin->lhs, visible_limit, needed);
        CollectReferencedLets(*bin->rhs, visible_limit, needed);
        return;
    }
    if (const auto *tern = std::get_if<TernaryExpr>(&expr.data)) {
        CollectReferencedLets(*tern->condition, visible_limit, needed);
        CollectReferencedLets(*tern->then_expr, visible_limit, needed);
        CollectReferencedLets(*tern->else_expr, visible_limit, needed);
        return;
    }
    if (const auto *call = std::get_if<CallExpr>(&expr.data)) {
        for (const auto &arg : call->args) {
            CollectReferencedLets(*arg, visible_limit, needed);
        }
    }
}

void ReactiveExprCompiler::PushOp(const ir::ReactiveOpDesc &op, int stack_delta,
                                  compiler::SourceSpan span)
{
    if (ops_.size() >= ui::kMaxReactiveOps) {
        lowerer_.Error(module_id_, span, "Reactive expression exceeds compile-time op budget (64)");
    }
    ops_.push_back(op);
    stack_depth_ += stack_delta;
    if (stack_depth_ < 0 || stack_depth_ > static_cast<int>(ui::kMaxReactiveStack)) {
        lowerer_.Error(module_id_, span,
                       "Reactive expression exceeds compile-time stack budget (32)");
    }
    max_stack_ = std::max(max_stack_, stack_depth_);
}

std::uint16_t ReactiveExprCompiler::InternRefSlot(const std::string &name,
                                                  compiler::SourceSpan span)
{
    for (std::size_t i = 0; i < refs_.size(); ++i) {
        if (refs_[i].name == name) {
            return static_cast<std::uint16_t>(i);
        }
    }
    if (refs_.size() >= ui::kMaxReactiveRefs) {
        lowerer_.Error(module_id_, span, "Behavior exceeds maximum ref signal target count (16)");
    }
    const auto slot = static_cast<std::uint16_t>(refs_.size());
    refs_.push_back({name, span});
    return slot;
}

void ReactiveExprCompiler::EmitExpr(const Expr &expr, std::size_t visible_let_limit,
                                    const std::vector<std::optional<std::uint16_t>> &let_slots)
{
    if (const auto *lit = std::get_if<LiteralExpr>(&expr.data)) {
        if (const auto *num = std::get_if<double>(&lit->value)) {
            if (!std::isfinite(*num)) {
                lowerer_.Error(module_id_, expr.span, "Non-finite number in reactive expression");
            }
            PushOp({ui::ReactiveOpCode::PushConst, 0U, 0U, *num}, 1, expr.span);
            return;
        }
        if (const auto *b = std::get_if<bool>(&lit->value)) {
            PushOp({ui::ReactiveOpCode::PushConst, 0U, 0U, *b ? 1.0 : 0.0}, 1, expr.span);
            return;
        }
        lowerer_.Error(module_id_, expr.span,
                       "Reactive scalar expressions only permit numeric and bool literals");
    }

    if (const auto *ident = std::get_if<IdentExpr>(&expr.data)) {
        if (const auto let_idx = FindLetBefore(ident->name, visible_let_limit);
            let_idx && let_slots[*let_idx]) {
            PushOp({ui::ReactiveOpCode::LoadLocal, *let_slots[*let_idx], 0U, 0.0}, 1, expr.span);
            return;
        }
        if (const auto ch_it = channels_.find(ident->name); ch_it != channels_.end()) {
            domains_ |= ui::SignalDomainBit(ui::SignalDomain::Channel);
            PushOp({ui::ReactiveOpCode::LoadChannel, ch_it->second, 0U, 0.0}, 1, expr.span);
            return;
        }
        if (const auto pit = env_.numeric_slots.find(ident->name);
            pit != env_.numeric_slots.end()) {
            domains_ |= ui::SignalDomainBit(ui::SignalDomain::Param);
            PushOp({ui::ReactiveOpCode::LoadParam, pit->second, 0U, 0.0}, 1, expr.span);
            return;
        }
        if (const auto constant = ui::FindMathConstant(ident->name)) {
            PushOp({ui::ReactiveOpCode::PushConst, 0U, 0U, *constant}, 1, expr.span);
            return;
        }
        if (const auto cit = lowerer_.Consts().find(ident->name); cit != lowerer_.Consts().end()) {
            if (cit->second.static_value.kind == ir::ValueKind::Number) {
                PushOp(
                    {ui::ReactiveOpCode::PushConst, 0U, 0U, cit->second.static_value.number_value},
                    1, expr.span);
                return;
            }
            if (cit->second.static_value.kind == ir::ValueKind::Bool) {
                PushOp({ui::ReactiveOpCode::PushConst, 0U, 0U,
                        cit->second.static_value.u32_a != 0U ? 1.0 : 0.0},
                       1, expr.span);
                return;
            }
        }
        lowerer_.Error(module_id_, expr.span,
                       "Unknown identifier '" + ident->name + "' in reactive expression");
    }

    if (const auto *member = std::get_if<MemberExpr>(&expr.data)) {
        if (const auto *builtin = std::get_if<BuiltinRootExpr>(&member->object->data);
            builtin && builtin->root == BuiltinRoot::State) {
            lowerer_.Error(module_id_, expr.span,
                           "Reactive expressions cannot read business 'state' directly; pass "
                           "constants as behavior parameters");
        }
        const auto sig =
            TryParseSignalAccess(lowerer_, module_id_, *member, expr.span, env_, child_var_);
        if (!sig) {
            lowerer_.Error(module_id_, expr.span,
                           "Unknown reactive signal access '." + member->member + "'");
        }
        domains_ |= ui::SignalDomainBit(ui::SignalDomainOf(sig->kind));
        if (sig->scope == ui::SignalScope::Ref) {
            const std::uint16_t slot = InternRefSlot(sig->ref_name, sig->ref_span);
            PushOp({ui::ReactiveOpCode::LoadRefSignal, slot, static_cast<std::uint16_t>(sig->kind),
                    0.0},
                   1, expr.span);
        } else {
            PushOp({ui::ReactiveOpCode::LoadSignal, static_cast<std::uint16_t>(sig->scope),
                    static_cast<std::uint16_t>(sig->kind), 0.0},
                   1, expr.span);
        }
        return;
    }

    if (const auto *unary = std::get_if<UnaryExpr>(&expr.data)) {
        EmitExpr(*unary->operand, visible_let_limit, let_slots);
        const auto code =
            unary->op == UnaryOp::Not ? ui::ReactiveOpCode::Not : ui::ReactiveOpCode::Neg;
        PushOp({code, 0U, 0U, 0.0}, 0, expr.span);
        return;
    }

    if (const auto *bin = std::get_if<BinaryExpr>(&expr.data)) {
        EmitExpr(*bin->lhs, visible_let_limit, let_slots);
        EmitExpr(*bin->rhs, visible_let_limit, let_slots);
        const auto code = MapBinaryOp(bin->op);
        if (!code) {
            lowerer_.Error(module_id_, expr.span,
                           "Unsupported binary operator in reactive expression");
        }
        PushOp({*code, 0U, 0U, 0.0}, -1, expr.span);
        return;
    }

    if (const auto *tern = std::get_if<TernaryExpr>(&expr.data)) {
        EmitExpr(*tern->condition, visible_let_limit, let_slots);
        EmitExpr(*tern->then_expr, visible_let_limit, let_slots);
        EmitExpr(*tern->else_expr, visible_let_limit, let_slots);
        PushOp({ui::ReactiveOpCode::Select, 0U, 0U, 0.0}, -2, expr.span);
        return;
    }

    if (const auto *call = std::get_if<CallExpr>(&expr.data)) {
        const auto *callee = std::get_if<IdentExpr>(&call->callee->data);
        if (!callee) {
            lowerer_.Error(module_id_, expr.span,
                           "Only pure scalar math functions are allowed in reactive expressions");
        }
        const auto math_fn = ui::FindReactiveMathFn(callee->name);
        if (!math_fn) {
            lowerer_.Error(module_id_, expr.span,
                           "Unknown reactive math function '" + callee->name + "'");
        }
        const std::uint8_t arity = ui::ExpectedReactiveMathArity(*math_fn);
        if (call->args.size() != arity) {
            lowerer_.Error(module_id_, expr.span,
                           "Reactive math function '" + callee->name + "' expects " +
                               std::to_string(arity) + " argument(s)");
        }
        for (const auto &arg : call->args) {
            EmitExpr(*arg, visible_let_limit, let_slots);
        }
        PushOp({ui::ReactiveOpCode::CallMath, static_cast<std::uint16_t>(*math_fn), arity, 0.0},
               1 - static_cast<int>(arity), expr.span);
        return;
    }

    lowerer_.Error(module_id_, expr.span, "Unsupported expression form in reactive behavior");
}

} // namespace prism::lumen::detail
