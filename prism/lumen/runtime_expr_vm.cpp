#include "prism/lumen/runtime.hpp"

#include <array>
#include <cmath>
#include <iomanip>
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

    void OpLoadSlot(const ir::ExprOp &op)
    {
        Push(ctx_.state.Scalar(op.arg_a));
    }

    void OpLoadItemField(const ir::ExprOp &op)
    {
        if (!ctx_.item_row || op.arg_b >= ctx_.item_row->fields.size()) {
            Push(RuntimeValue{});
            return;
        }
        Push(ctx_.item_row->fields[op.arg_b]);
    }

    void OpLoadViewportWidth(const ir::ExprOp &)
    {
        Push(ctx_.viewport_width);
    }

    void OpLoadViewportHeight(const ir::ExprOp &)
    {
        Push(ctx_.viewport_height);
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

    void Dispatch(const ir::ExprOp &op)
    {
        static constexpr std::array<OpHandler, 29> kHandlers = {
            &ExprVm::OpPushNumber,
            &ExprVm::OpPushBool,
            &ExprVm::OpPushString,
            &ExprVm::OpPushU32,
            &ExprVm::OpPushU32,
            &ExprVm::OpPushThemeToken,
            &ExprVm::OpPushU32,
            &ExprVm::OpPushU32,
            &ExprVm::OpLoadSlot,
            &ExprVm::OpLoadItemField,
            &ExprVm::OpLoadViewportWidth,
            &ExprVm::OpLoadViewportHeight,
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
            &ExprVm::OpSelect,
            &ExprVm::OpToString,
            &ExprVm::OpConcat,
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
