#include "builtin_expr_p.hpp"
#include "prism/lumen/runtime.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <span>
#include <sstream>
#include <stdexcept>

namespace prism::lumen {

namespace {

static bool AsBool(const RuntimeValue &val) noexcept
{
    if (const auto *b = std::get_if<bool>(&val)) {
        return *b;
    }

    if (const auto *n = std::get_if<double>(&val)) {
        return *n != 0.0;
    }

    if (const auto *s = std::get_if<std::string>(&val)) {
        return !s->empty();
    }

    return false;
}

static double AsNumber(const RuntimeValue &val) noexcept
{
    if (const auto *n = std::get_if<double>(&val)) {
        return *n;
    }

    if (const auto *b = std::get_if<bool>(&val)) {
        return *b ? 1.0 : 0.0;
    }

    return 0.0;
}

static bool ValuesEqual(const RuntimeValue &lhs, const RuntimeValue &rhs) noexcept
{
    if (lhs.index() == rhs.index()) {
        return lhs == rhs;
    }

    if ((std::holds_alternative<double>(lhs) || std::holds_alternative<bool>(lhs)) &&
        (std::holds_alternative<double>(rhs) || std::holds_alternative<bool>(rhs))) {
        return AsNumber(lhs) == AsNumber(rhs);
    }

    return false;
}

static RuntimeValue EvalBuiltinMin(std::span<const RuntimeValue> args)
{
    return std::min(AsNumber(args[0]), AsNumber(args[1]));
}

static RuntimeValue EvalBuiltinMax(std::span<const RuntimeValue> args)
{
    return std::max(AsNumber(args[0]), AsNumber(args[1]));
}

static RuntimeValue EvalBuiltinClamp(std::span<const RuntimeValue> args)
{
    const double lo = AsNumber(args[1]);
    const double hi = AsNumber(args[2]);
    return std::clamp(AsNumber(args[0]), std::min(lo, hi), std::max(lo, hi));
}

static RuntimeValue EvalBuiltinAbs(std::span<const RuntimeValue> args)
{
    return std::abs(AsNumber(args[0]));
}

static RuntimeValue EvalBuiltinRound(std::span<const RuntimeValue> args)
{
    return std::round(AsNumber(args[0]));
}

static RuntimeValue EvalBuiltinFloor(std::span<const RuntimeValue> args)
{
    return std::floor(AsNumber(args[0]));
}

static RuntimeValue EvalBuiltinCeil(std::span<const RuntimeValue> args)
{
    return std::ceil(AsNumber(args[0]));
}

static RuntimeValue EvalBuiltinLen(std::span<const RuntimeValue> args)
{
    if (const auto *s = std::get_if<std::string>(&args[0])) {
        return static_cast<double>(s->size());
    }
    return 0.0;
}

static RuntimeValue EvalBuiltinEmpty(std::span<const RuntimeValue> args)
{
    if (const auto *s = std::get_if<std::string>(&args[0])) {
        return s->empty();
    }
    return true;
}

static RuntimeValue EvalBuiltinFormat(std::span<const RuntimeValue> args)
{
    if (args.size() == 1U) {
        return FormatRuntimeValue(args[0]);
    }
    const double value = AsNumber(args[0]);
    const int digits = std::clamp(static_cast<int>(std::lround(AsNumber(args[1]))), 0, 6);
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(digits) << value;
    return oss.str();
}

static double SanitizeNumber(double v) noexcept
{
    return std::isfinite(v) ? v : 0.0;
}

static RuntimeValue EvalBuiltinAlpha(std::span<const RuntimeValue> args)
{
    const std::uint32_t rgba =
        std::holds_alternative<std::uint32_t>(args[0]) ? std::get<std::uint32_t>(args[0]) : 0U;
    return ApplyColorAlpha(rgba, AsNumber(args[1]));
}

static RuntimeValue EvalBuiltinSin(std::span<const RuntimeValue> args)
{
    return SanitizeNumber(std::sin(AsNumber(args[0])));
}

static RuntimeValue EvalBuiltinCos(std::span<const RuntimeValue> args)
{
    return SanitizeNumber(std::cos(AsNumber(args[0])));
}

static RuntimeValue EvalBuiltinTan(std::span<const RuntimeValue> args)
{
    return SanitizeNumber(std::tan(AsNumber(args[0])));
}

static RuntimeValue EvalBuiltinSqrt(std::span<const RuntimeValue> args)
{
    const double v = AsNumber(args[0]);
    return v > 0.0 ? SanitizeNumber(std::sqrt(v)) : 0.0;
}

static RuntimeValue EvalBuiltinPow(std::span<const RuntimeValue> args)
{
    return SanitizeNumber(std::pow(AsNumber(args[0]), AsNumber(args[1])));
}

static RuntimeValue EvalBuiltinExp(std::span<const RuntimeValue> args)
{
    return SanitizeNumber(std::exp(std::clamp(AsNumber(args[0]), -64.0, 64.0)));
}

static RuntimeValue EvalBuiltinLerp(std::span<const RuntimeValue> args)
{
    return SanitizeNumber(std::lerp(AsNumber(args[0]), AsNumber(args[1]), AsNumber(args[2])));
}

static RuntimeValue EvalBuiltinSmoothstep(std::span<const RuntimeValue> args)
{
    const double e0 = AsNumber(args[0]);
    const double e1 = AsNumber(args[1]);
    const double x = AsNumber(args[2]);
    const double span = e1 - e0;
    if (std::abs(span) <= 1e-12) {
        return x < e0 ? 0.0 : 1.0;
    }
    const double t = std::clamp((x - e0) / span, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

static RuntimeValue EvalBuiltinRemap(std::span<const RuntimeValue> args)
{
    const double x = AsNumber(args[0]);
    const double in_lo = AsNumber(args[1]);
    const double in_hi = AsNumber(args[2]);
    const double out_lo = AsNumber(args[3]);
    const double out_hi = AsNumber(args[4]);
    const double span = in_hi - in_lo;
    if (std::abs(span) <= 1e-12) {
        return out_lo;
    }
    const double t = (x - in_lo) / span;
    return SanitizeNumber(std::lerp(out_lo, out_hi, t));
}

static RuntimeValue EvalBuiltinSign(std::span<const RuntimeValue> args)
{
    const double v = AsNumber(args[0]);
    return v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0);
}

static RuntimeValue EvalBuiltinContains(std::span<const RuntimeValue> args)
{
    const auto *haystack = std::get_if<std::string>(&args[0]);
    const auto *needle = std::get_if<std::string>(&args[1]);
    if (!haystack || !needle) {
        return false;
    }
    return haystack->find(*needle) != std::string::npos;
}

static unsigned char AsciiLower(char ch) noexcept
{
    const auto u = static_cast<unsigned char>(ch);
    return (u >= 'A' && u <= 'Z') ? static_cast<unsigned char>(u + ('a' - 'A')) : u;
}

static RuntimeValue EvalBuiltinContainsCi(std::span<const RuntimeValue> args)
{
    const auto *haystack = std::get_if<std::string>(&args[0]);
    const auto *needle = std::get_if<std::string>(&args[1]);
    if (!haystack || !needle) {
        return false;
    }
    if (needle->empty()) {
        return true;
    }
    if (needle->size() > haystack->size()) {
        return false;
    }
    const std::size_t limit = haystack->size() - needle->size();
    for (std::size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle->size(); ++j) {
            if (AsciiLower((*haystack)[i + j]) != AsciiLower((*needle)[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

using BuiltinEvaluator = RuntimeValue (*)(std::span<const RuntimeValue>);

inline constexpr std::array<BuiltinEvaluator, static_cast<std::size_t>(ir::BuiltinFn::Count)>
    kBuiltinEvaluators = {
        &EvalBuiltinMin,   &EvalBuiltinMax,      &EvalBuiltinClamp,      &EvalBuiltinAbs,
        &EvalBuiltinRound, &EvalBuiltinFloor,    &EvalBuiltinCeil,       &EvalBuiltinLen,
        &EvalBuiltinEmpty, &EvalBuiltinFormat,   &EvalBuiltinAlpha,      &EvalBuiltinSin,
        &EvalBuiltinCos,   &EvalBuiltinTan,      &EvalBuiltinSqrt,       &EvalBuiltinPow,
        &EvalBuiltinExp,   &EvalBuiltinLerp,     &EvalBuiltinSmoothstep, &EvalBuiltinRemap,
        &EvalBuiltinSign,  &EvalBuiltinContains, &EvalBuiltinContainsCi,
};

class ExprVm {
public:
    explicit ExprVm(const ExprEvalContext &ctx) : ctx_(ctx)
    {
    }

    RuntimeValue Run(std::uint32_t expr_index)
    {
        if (expr_index >= ctx_.ir.exprs.size()) {
            throw std::out_of_range("Expression index out of range");
        }

        const auto &slice = ctx_.ir.exprs[expr_index];
        if (slice.ops.count > ir::kMaxExprSteps ||
            slice.ops.offset + slice.ops.count > ctx_.ir.expr_ops.size()) {
            throw std::runtime_error("Expression slice exceeds safety bounds");
        }

        stack_.clear();
        stack_.reserve(slice.max_stack + 2U);

        for (std::uint32_t i = 0; i < slice.ops.count; ++i) {
            Dispatch(ctx_.ir.expr_ops[slice.ops.offset + i]);
        }

        return stack_.empty() ? RuntimeValue{} : std::move(stack_.back());
    }

private:
    using OpHandler = void (ExprVm::*)(const ir::ExprOp &);

    RuntimeValue Pop()
    {
        if (stack_.empty()) {
            throw std::runtime_error("Expression VM stack underflow");
        }
        RuntimeValue top = std::move(stack_.back());
        stack_.pop_back();
        return top;
    }

    void Push(RuntimeValue val)
    {
        if (stack_.size() >= ir::kMaxExprDepth + 8U) {
            throw std::runtime_error("Expression VM stack overflow");
        }
        stack_.push_back(std::move(val));
    }

    void OpPushNumber(const ir::ExprOp &op)
    {
        Push(op.number_arg);
    }

    void OpPushBool(const ir::ExprOp &op)
    {
        Push(op.arg_a != 0U);
    }

    void OpPushString(const ir::ExprOp &op)
    {
        Push(std::string(ctx_.ir.String({op.arg_a, op.arg_b})));
    }

    void OpPushU32(const ir::ExprOp &op)
    {
        Push(op.arg_a);
    }

    void OpPushThemeToken(const ir::ExprOp &op)
    {
        Push(std::string(PRISM_LUMEN_THEME_TOKEN_PREFIX) +
             std::string(ctx_.ir.String({op.arg_a, op.arg_b})));
    }

    void OpPushGradient(const ir::ExprOp &op)
    {
        Push(GradientId{op.arg_a});
    }

    void OpLoadSlot(const ir::ExprOp &op)
    {
        Push(ctx_.state.Scalar(op.arg_a));
    }

    const LoopEvalFrame *ResolveLoopFrame(std::uint32_t depth) const noexcept
    {
        if (!ctx_.loop_frames.empty()) {
            if (depth >= ctx_.loop_frames.size()) {
                return nullptr;
            }
            return &ctx_.loop_frames[ctx_.loop_frames.size() - 1U - depth];
        }
        return nullptr;
    }

    void OpLoadItemField(const ir::ExprOp &op)
    {
        const StructRow *row = nullptr;
        if (const auto *frame = ResolveLoopFrame(op.arg_a)) {
            row = frame->row;
        } else if (op.arg_a == 0U) {
            row = ctx_.item_row;
        }
        if (!row || op.arg_b >= row->fields.size()) {
            Push(RuntimeValue{});
            return;
        }
        Push(row->fields[op.arg_b]);
    }

    void OpLoadLoopIndex(const ir::ExprOp &op)
    {
        if (const auto *frame = ResolveLoopFrame(op.arg_a)) {
            Push(static_cast<double>(frame->index));
            return;
        }
        Push(op.arg_a == 0U ? static_cast<double>(ctx_.row_index) : 0.0);
    }

    void OpLoadLoopCount(const ir::ExprOp &op)
    {
        if (const auto *frame = ResolveLoopFrame(op.arg_a)) {
            Push(static_cast<double>(frame->count));
            return;
        }
        Push(op.arg_a == 0U ? static_cast<double>(ctx_.row_count) : 0.0);
    }

    void OpLoadModelMetric(const ir::ExprOp &op)
    {
        if (!ctx_.models || op.arg_a >= static_cast<std::uint32_t>(ir::ModelMetricKind::Count)) {
            Push(RuntimeValue{});
            return;
        }
        Push(ctx_.models->EvaluateMetric(ctx_.ir, ctx_.state,
                                         static_cast<ir::ModelMetricKind>(op.arg_a), op.arg_b));
    }

    void OpNot(const ir::ExprOp &)
    {
        Push(!AsBool(Pop()));
    }

    void OpNeg(const ir::ExprOp &)
    {
        Push(-AsNumber(Pop()));
    }

    void OpAnd(const ir::ExprOp &)
    {
        const RuntimeValue rhs = Pop();
        const RuntimeValue lhs = Pop();
        Push(AsBool(lhs) && AsBool(rhs));
    }

    void OpOr(const ir::ExprOp &)
    {
        const RuntimeValue rhs = Pop();
        const RuntimeValue lhs = Pop();
        Push(AsBool(lhs) || AsBool(rhs));
    }

    void OpEq(const ir::ExprOp &)
    {
        const RuntimeValue rhs = Pop();
        const RuntimeValue lhs = Pop();
        Push(ValuesEqual(lhs, rhs));
    }

    void OpNe(const ir::ExprOp &)
    {
        const RuntimeValue rhs = Pop();
        const RuntimeValue lhs = Pop();
        Push(!ValuesEqual(lhs, rhs));
    }

    void OpLt(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(lhs < rhs);
    }

    void OpLe(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(lhs <= rhs);
    }

    void OpGt(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(lhs > rhs);
    }

    void OpGe(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(lhs >= rhs);
    }

    void OpAdd(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(lhs + rhs);
    }

    void OpSub(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(lhs - rhs);
    }

    void OpMul(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(lhs * rhs);
    }

    void OpDiv(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(std::abs(rhs) > 1e-12 ? (lhs / rhs) : 0.0);
    }

    void OpMod(const ir::ExprOp &)
    {
        const double rhs = AsNumber(Pop());
        const double lhs = AsNumber(Pop());
        Push(std::abs(rhs) > 1e-12 ? std::fmod(lhs, rhs) : 0.0);
    }

    void OpSelect(const ir::ExprOp &)
    {
        RuntimeValue else_val = Pop();
        RuntimeValue then_val = Pop();
        const RuntimeValue cond = Pop();
        Push(AsBool(cond) ? std::move(then_val) : std::move(else_val));
    }

    void OpToString(const ir::ExprOp &)
    {
        Push(FormatRuntimeValue(Pop()));
    }

    void OpConcat(const ir::ExprOp &op)
    {
        const std::uint32_t count = op.arg_a;
        if (count > stack_.size()) {
            throw std::runtime_error("Concat operand count exceeds VM stack");
        }
        const std::size_t base = stack_.size() - count;
        std::string combined;
        for (std::uint32_t i = 0; i < count; ++i) {
            combined += FormatRuntimeValue(stack_[base + i]);
        }
        stack_.resize(base);
        Push(std::move(combined));
    }

    void OpCallBuiltin(const ir::ExprOp &op)
    {
        const std::size_t fn_idx = op.arg_a;
        const std::uint32_t argc = op.arg_b;
        if (fn_idx >= kBuiltinEvaluators.size()) {
            throw std::runtime_error("Unknown builtin expression function");
        }
        const auto &spec = kBuiltinExprSpecs[fn_idx];
        if (argc < spec.min_args || argc > spec.max_args || argc > stack_.size()) {
            throw std::runtime_error("Invalid builtin expression argument count");
        }
        const std::size_t base = stack_.size() - argc;
        RuntimeValue result =
            kBuiltinEvaluators[fn_idx](std::span<const RuntimeValue>(stack_.data() + base, argc));
        stack_.resize(base);
        Push(std::move(result));
    }

    void Dispatch(const ir::ExprOp &op)
    {
        static constexpr std::array<OpHandler, 32> kHandlers = {
            &ExprVm::OpPushNumber,
            &ExprVm::OpPushBool,
            &ExprVm::OpPushString,
            &ExprVm::OpPushU32,
            &ExprVm::OpPushU32,
            &ExprVm::OpPushThemeToken,
            &ExprVm::OpPushU32,
            &ExprVm::OpPushGradient,
            &ExprVm::OpLoadSlot,
            &ExprVm::OpLoadItemField,
            &ExprVm::OpLoadLoopIndex,
            &ExprVm::OpLoadLoopCount,
            &ExprVm::OpLoadModelMetric,
            &ExprVm::OpNot,
            &ExprVm::OpNeg,
            &ExprVm::OpAnd,
            &ExprVm::OpOr,
            &ExprVm::OpEq,
            &ExprVm::OpNe,
            &ExprVm::OpLt,
            &ExprVm::OpLe,
            &ExprVm::OpGt,
            &ExprVm::OpGe,
            &ExprVm::OpAdd,
            &ExprVm::OpSub,
            &ExprVm::OpMul,
            &ExprVm::OpDiv,
            &ExprVm::OpMod,
            &ExprVm::OpSelect,
            &ExprVm::OpToString,
            &ExprVm::OpConcat,
            &ExprVm::OpCallBuiltin,
        };

        const auto index = static_cast<std::size_t>(op.opcode);
        if (index >= kHandlers.size()) {
            throw std::runtime_error("Unknown ExprOpCode");
        }
        (this->*kHandlers[index])(op);
    }

    const ExprEvalContext &ctx_;
    std::vector<RuntimeValue> stack_;
};

} // namespace

std::string FormatRuntimeValue(const RuntimeValue &value)
{
    if (const auto *s = std::get_if<std::string>(&value)) {
        return *s;
    }

    if (const auto *b = std::get_if<bool>(&value)) {
        return *b ? "true" : "false";
    }

    if (const auto *n = std::get_if<double>(&value)) {
        if (std::floor(*n) == *n && std::abs(*n) < 1e15) {
            return std::to_string(static_cast<std::int64_t>(*n));
        }
        std::ostringstream oss;
        oss << std::setprecision(6) << *n;
        return oss.str();
    }

    if (const auto *u = std::get_if<std::uint32_t>(&value)) {
        return std::to_string(*u);
    }

    return {};
}

RuntimeValue EvaluateExpr(const ExprEvalContext &ctx, std::uint32_t expr_index)
{
    ExprVm vm(ctx);
    return vm.Run(expr_index);
}

bool EvaluateBoolExpr(const ExprEvalContext &ctx, std::uint32_t expr_index)
{
    return AsBool(EvaluateExpr(ctx, expr_index));
}

} // namespace prism::lumen
