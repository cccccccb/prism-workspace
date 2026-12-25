#include "builtin_expr_p.hpp"
#include "lowerer_p.hpp"

#include "prism/compiler/error.hpp"
#include "prism/contracts/display_list.hpp"
#include "prism/contracts/gradient.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <variant>

namespace prism::lumen {

namespace {

class ExprEmitter {
public:
    ExprEmitter(IrLowerer &lowerer, const EvalScope &scope) : lowerer_(lowerer), scope_(scope)
    {
    }

    BoundExpr Compile(const Expr &expr, std::optional<ir::ValueType> expected,
                      EnumDomain enum_domain)
    {
        if (const auto *local_mut = std::get_if<LocalMutationExpr>(&expr.data)) {
            BoundExpr bound;
            bound.is_static = true;
            bound.type = ir::ValueType::ActionRef;
            bound.static_value.kind = ir::ValueKind::LocalMutation;
            bound.static_value.u32_a =
                lowerer_.RegisterLocalMutation(*local_mut, scope_, expr.span);
            return bound;
        }

        if (const auto *call = std::get_if<CallExpr>(&expr.data)) {
            if (IsActionRootCall(*call)) {
                BoundExpr bound;
                bound.is_static = true;
                bound.type = ir::ValueType::ActionRef;
                bound.static_value.kind = ir::ValueKind::ActionCall;
                bound.static_value.u32_a = lowerer_.RegisterActionCall(*call, scope_, expr.span);
                return bound;
            }
        }

        if (auto folded = TryStaticEval(expr, expected, enum_domain)) {
            return *folded;
        }

        const std::uint32_t start_op = static_cast<std::uint32_t>(lowerer_.Ir().expr_ops.size());
        const ir::ValueType result_type = EmitNode(expr, expected, enum_domain);

        const std::uint32_t op_count =
            static_cast<std::uint32_t>(lowerer_.Ir().expr_ops.size()) - start_op;
        if (op_count > lowerer_.Options().max_expr_steps) {
            lowerer_.Error(scope_.module_id, expr.span,
                           "Pure expression exceeds compile-time step budget");
        }

        ir::ExprSlice slice;
        slice.ops = {start_op, op_count};
        slice.result_type = result_type;
        slice.max_stack = max_stack_;
        slice.step_count = static_cast<std::uint16_t>(op_count);

        const std::uint32_t expr_index = static_cast<std::uint32_t>(lowerer_.Ir().exprs.size());
        lowerer_.Ir().exprs.push_back(slice);

        BoundExpr bound;
        bound.is_static = false;
        bound.type = result_type;
        bound.expr_index = expr_index;
        bound.uses_theme_token = uses_theme_;
        bound.uses_item_field = uses_item_field_;
        bound.touched_slots = std::move(touched_slots_);
        return bound;
    }

private:
    static bool IsActionRootCall(const CallExpr &call) noexcept
    {
        const auto *member = std::get_if<MemberExpr>(&call.callee->data);
        const auto *root_builtin =
            member ? std::get_if<BuiltinRootExpr>(&member->object->data) : nullptr;
        return root_builtin && root_builtin->root == BuiltinRoot::Actions;
    }

    void PushOp(ir::ExprOp op, int stack_delta)
    {
        lowerer_.Ir().expr_ops.push_back(op);
        const int next_depth = static_cast<int>(stack_depth_) + stack_delta;
        stack_depth_ = next_depth > 0 ? static_cast<std::uint16_t>(next_depth) : 0U;
        if (stack_depth_ > max_stack_) {
            max_stack_ = stack_depth_;
        }
    }

    void RecordSlot(std::uint32_t slot_id)
    {
        if (std::find(touched_slots_.begin(), touched_slots_.end(), slot_id) ==
            touched_slots_.end()) {
            touched_slots_.push_back(slot_id);
        }
    }

    std::optional<BoundExpr> TryStaticEval(const Expr &expr, std::optional<ir::ValueType> expected,
                                           EnumDomain enum_domain)
    {
        if (const auto *lit = std::get_if<LiteralExpr>(&expr.data)) {
            BoundExpr out;
            out.is_static = true;
            if (lit->is_color) {
                out.type = ir::ValueType::Color;
                out.static_value.kind = ir::ValueKind::Color;
                out.static_value.u32_a = std::get<std::uint32_t>(lit->value);
                return out;
            }
            if (const auto *num = std::get_if<double>(&lit->value)) {
                out.type = ir::ValueType::Number;
                out.static_value.kind = ir::ValueKind::Number;
                out.static_value.number_value = *num;
                return out;
            }
            if (const auto *b = std::get_if<bool>(&lit->value)) {
                out.type = ir::ValueType::Bool;
                out.static_value.kind = ir::ValueKind::Bool;
                out.static_value.u32_a = *b ? 1U : 0U;
                return out;
            }
            const auto &str = std::get<std::string>(lit->value);
            if (enum_domain == EnumDomain::Icon) {
                const auto normalized = NormalizeIconName(str);
                if (!normalized) {
                    lowerer_.Error(scope_.module_id, expr.span, "Invalid icon name '" + str + "'");
                }
                const auto slice = lowerer_.InternString(*normalized);
                out.type = ir::ValueType::Icon;
                out.static_value.kind = ir::ValueKind::String;
                out.static_value.u32_a = slice.offset;
                out.static_value.u32_b = slice.length;
                return out;
            }
            if (enum_domain != EnumDomain::None) {
                if (const auto resolved = ResolveEnumValue(enum_domain, str)) {
                    out.type = ir::ValueType::Enum;
                    out.static_value.kind = ir::ValueKind::Enum;
                    out.static_value.u32_a = *resolved;
                    return out;
                }
            }
            out.type = ir::ValueType::String;
            const auto slice = lowerer_.InternString(str);
            out.static_value.kind = ir::ValueKind::String;
            out.static_value.u32_a = slice.offset;
            out.static_value.u32_b = slice.length;
            return out;
        }

        if (const auto *theme = std::get_if<ThemeTokenExpr>(&expr.data)) {
            BoundExpr out;
            out.is_static = true;
            out.uses_theme_token = true;
            out.type =
                expected.value_or(InferThemeTokenType(theme->name).value_or(ir::ValueType::Color));
            const auto slice = lowerer_.InternString(theme->name);
            out.static_value.kind = ir::ValueKind::ThemeToken;
            out.static_value.u32_a = slice.offset;
            out.static_value.u32_b = slice.length;
            return out;
        }

        if (const auto *en = std::get_if<EnumLiteralExpr>(&expr.data)) {
            const EnumDomain domain =
                enum_domain != EnumDomain::None
                    ? enum_domain
                    : (expected == ir::ValueType::Icon ? EnumDomain::Icon : EnumDomain::None);
            if (domain == EnumDomain::None) {
                lowerer_.Error(scope_.module_id, expr.span,
                               "Enum literal '." + en->name + "' used without typed enum context");
            }
            if (domain == EnumDomain::Icon) {
                const auto normalized = NormalizeIconName(en->name);
                if (!normalized) {
                    lowerer_.Error(scope_.module_id, expr.span,
                                   "Invalid icon literal '." + en->name + "'");
                }
                const auto slice = lowerer_.InternString(*normalized);
                BoundExpr out;
                out.is_static = true;
                out.type = ir::ValueType::Icon;
                out.static_value.kind = ir::ValueKind::String;
                out.static_value.u32_a = slice.offset;
                out.static_value.u32_b = slice.length;
                return out;
            }
            const auto value = ResolveEnumValue(domain, en->name);
            if (!value) {
                lowerer_.Error(scope_.module_id, expr.span,
                               "Unknown enum literal '." + en->name + "'");
            }
            BoundExpr out;
            out.is_static = true;
            out.type = ir::ValueType::Enum;
            out.static_value.kind = ir::ValueKind::Enum;
            out.static_value.u32_a = *value;
            return out;
        }

        if (const auto *grad = std::get_if<GradientExpr>(&expr.data)) {
            const auto parsed = contracts::ParseGradientTemplate(grad->spec);
            if (!parsed) {
                lowerer_.Error(scope_.module_id, expr.span,
                               "Invalid gradient expression '" + grad->spec + "'");
            }
            const std::uint32_t gradient_id = lowerer_.InternGradient(*parsed);
            BoundExpr out;
            out.is_static = true;
            out.uses_theme_token = parsed->uses_theme_token;
            out.type = ir::ValueType::Color;
            out.static_value.kind = ir::ValueKind::Gradient;
            out.static_value.u32_a = gradient_id;
            out.static_value.u32_b = 0U;
            return out;
        }

        if (const auto *asset = std::get_if<AssetExpr>(&expr.data)) {
            const std::uint32_t asset_id = lowerer_.RegisterAsset(
                asset->path, lowerer_.Module(scope_.module_id).ast.origin, expr.span);
            BoundExpr out;
            out.is_static = true;
            out.type = ir::ValueType::Asset;
            out.static_value.kind = ir::ValueKind::AssetId;
            out.static_value.u32_a = asset_id;
            return out;
        }

        if (const auto *ident = std::get_if<IdentExpr>(&expr.data)) {
            if (const auto pit = scope_.params.find(ident->name); pit != scope_.params.end()) {
                if (pit->second.is_static) {
                    return pit->second;
                }
                return std::nullopt;
            }
            if (const auto cit = lowerer_.Consts().find(ident->name);
                cit != lowerer_.Consts().end()) {
                return cit->second;
            }
            if (ident->name == "PI" || ident->name == "TAU") {
                BoundExpr out;
                out.is_static = true;
                out.type = ir::ValueType::Number;
                out.static_value.kind = ir::ValueKind::Number;
                out.static_value.number_value =
                    ident->name == "PI" ? std::numbers::pi : (2.0 * std::numbers::pi);
                return out;
            }
            return std::nullopt;
        }

        if (const auto *ternary = std::get_if<TernaryExpr>(&expr.data)) {
            if (const auto cond =
                    TryStaticEval(*ternary->condition, ir::ValueType::Bool, EnumDomain::None);
                cond && cond->is_static && cond->static_value.kind == ir::ValueKind::Bool) {
                const Expr &branch =
                    cond->static_value.u32_a != 0U ? *ternary->then_expr : *ternary->else_expr;
                return TryStaticEval(branch, expected, enum_domain);
            }
            return std::nullopt;
        }

        if (const auto *bin = std::get_if<BinaryExpr>(&expr.data)) {
            const auto lhs = TryStaticEval(*bin->lhs, std::nullopt, EnumDomain::None);
            const auto rhs = TryStaticEval(*bin->rhs, std::nullopt, EnumDomain::None);
            if (!lhs || !rhs || !lhs->is_static || !rhs->is_static) {
                return std::nullopt;
            }
            if (lhs->static_value.kind == ir::ValueKind::String &&
                rhs->static_value.kind == ir::ValueKind::String &&
                (bin->op == BinaryOp::Eq || bin->op == BinaryOp::Ne)) {
                const auto a =
                    lowerer_.Ir().String({lhs->static_value.u32_a, lhs->static_value.u32_b});
                const auto b =
                    lowerer_.Ir().String({rhs->static_value.u32_a, rhs->static_value.u32_b});
                BoundExpr out;
                out.is_static = true;
                out.type = ir::ValueType::Bool;
                out.static_value.kind = ir::ValueKind::Bool;
                out.static_value.u32_a = (bin->op == BinaryOp::Eq ? (a == b) : (a != b)) ? 1U : 0U;
                return out;
            }
            if (lhs->static_value.kind == ir::ValueKind::Number &&
                rhs->static_value.kind == ir::ValueKind::Number) {
                const double a = lhs->static_value.number_value;
                const double b = rhs->static_value.number_value;
                BoundExpr out;
                out.is_static = true;
                if (bin->op == BinaryOp::Add || bin->op == BinaryOp::Sub ||
                    bin->op == BinaryOp::Mul || bin->op == BinaryOp::Div ||
                    bin->op == BinaryOp::Mod) {
                    out.type = ir::ValueType::Number;
                    out.static_value.kind = ir::ValueKind::Number;
                    if (bin->op == BinaryOp::Add) {
                        out.static_value.number_value = a + b;
                    } else if (bin->op == BinaryOp::Sub) {
                        out.static_value.number_value = a - b;
                    } else if (bin->op == BinaryOp::Mul) {
                        out.static_value.number_value = a * b;
                    } else if (bin->op == BinaryOp::Div) {
                        out.static_value.number_value = std::abs(b) > 1e-12 ? (a / b) : 0.0;
                    } else {
                        out.static_value.number_value = std::abs(b) > 1e-12 ? std::fmod(a, b) : 0.0;
                    }
                    return out;
                }
            }
            return std::nullopt;
        }

        if (const auto *unary = std::get_if<UnaryExpr>(&expr.data)) {
            const auto operand = TryStaticEval(*unary->operand, std::nullopt, EnumDomain::None);
            if (!operand || !operand->is_static) {
                return std::nullopt;
            }
            if (unary->op == UnaryOp::Not && operand->static_value.kind == ir::ValueKind::Bool) {
                BoundExpr out = *operand;
                out.static_value.u32_a = operand->static_value.u32_a == 0U ? 1U : 0U;
                return out;
            }
            if (unary->op == UnaryOp::Neg && operand->static_value.kind == ir::ValueKind::Number) {
                BoundExpr out = *operand;
                out.static_value.number_value = -operand->static_value.number_value;
                return out;
            }
        }

        return std::nullopt;
    }

    void EmitStaticPush(const BoundExpr &val)
    {
        if (val.uses_theme_token) {
            uses_theme_ = true;
        }
        ir::ExprOp op;
        switch (val.static_value.kind) {
        case ir::ValueKind::Number:
            op.opcode = ir::ExprOpCode::PushNumber;
            op.number_arg = val.static_value.number_value;
            break;
        case ir::ValueKind::Bool:
            op.opcode = ir::ExprOpCode::PushBool;
            op.arg_a = val.static_value.u32_a;
            break;
        case ir::ValueKind::String:
            op.opcode = ir::ExprOpCode::PushString;
            op.arg_a = val.static_value.u32_a;
            op.arg_b = val.static_value.u32_b;
            break;
        case ir::ValueKind::Color:
            op.opcode = ir::ExprOpCode::PushColor;
            op.arg_a = val.static_value.u32_a;
            break;
        case ir::ValueKind::Enum:
            op.opcode = ir::ExprOpCode::PushEnum;
            op.arg_a = val.static_value.u32_a;
            break;
        case ir::ValueKind::ThemeToken:
            op.opcode = ir::ExprOpCode::PushThemeToken;
            op.arg_a = val.static_value.u32_a;
            op.arg_b = val.static_value.u32_b;
            break;
        case ir::ValueKind::AssetId:
            op.opcode = ir::ExprOpCode::PushAsset;
            op.arg_a = val.static_value.u32_a;
            break;
        case ir::ValueKind::Gradient:
            op.opcode = ir::ExprOpCode::PushGradient;
            op.arg_a = val.static_value.u32_a;
            op.arg_b = 0U;
            break;
        default:
            op.opcode = ir::ExprOpCode::PushBool;
            op.arg_a = 0U;
            break;
        }
        PushOp(op, 1);
    }

    ir::ValueType EmitNode(const Expr &expr, std::optional<ir::ValueType> expected,
                           EnumDomain enum_domain)
    {
        if (const auto folded = TryStaticEval(expr, expected, enum_domain)) {
            EmitStaticPush(*folded);
            return folded->type;
        }

        if (const auto *ident = std::get_if<IdentExpr>(&expr.data)) {
            if (const auto pit = scope_.params.find(ident->name); pit != scope_.params.end()) {
                const BoundExpr &param = pit->second;
                if (param.is_static) {
                    EmitStaticPush(param);
                    return param.type;
                }
                const auto &slice = lowerer_.Ir().exprs.at(param.expr_index);
                for (std::uint32_t i = 0; i < slice.ops.count; ++i) {
                    lowerer_.Ir().expr_ops.push_back(lowerer_.Ir().expr_ops[slice.ops.offset + i]);
                }
                stack_depth_ = static_cast<std::uint16_t>(stack_depth_ + 1U);
                if (static_cast<std::uint16_t>(stack_depth_ + slice.max_stack) > max_stack_) {
                    max_stack_ = static_cast<std::uint16_t>(stack_depth_ + slice.max_stack);
                }
                uses_theme_ = uses_theme_ || param.uses_theme_token;
                uses_item_field_ = uses_item_field_ || param.uses_item_field;
                for (const std::uint32_t slot_id : param.touched_slots) {
                    RecordSlot(slot_id);
                }
                return param.type;
            }
            lowerer_.Error(scope_.module_id, expr.span, "Unknown identifier '" + ident->name + "'");
        }

        if (const auto *member = std::get_if<MemberExpr>(&expr.data)) {
            return EmitMember(*member, expr.span);
        }

        if (const auto *unary = std::get_if<UnaryExpr>(&expr.data)) {
            const ir::ValueType operand_type =
                EmitNode(*unary->operand, std::nullopt, EnumDomain::None);
            if (unary->op == UnaryOp::Not) {
                if (operand_type != ir::ValueType::Bool) {
                    lowerer_.Error(scope_.module_id, expr.span, "'!' requires a bool operand");
                }
                PushOp({ir::ExprOpCode::Not, 0, 0, 0.0}, 0);
                return ir::ValueType::Bool;
            }
            if (operand_type != ir::ValueType::Number) {
                lowerer_.Error(scope_.module_id, expr.span, "Unary '-' requires a number operand");
            }
            PushOp({ir::ExprOpCode::Neg, 0, 0, 0.0}, 0);
            return ir::ValueType::Number;
        }

        if (const auto *bin = std::get_if<BinaryExpr>(&expr.data)) {
            return EmitBinary(*bin, expr.span);
        }

        if (const auto *ternary = std::get_if<TernaryExpr>(&expr.data)) {
            const ir::ValueType cond_type =
                EmitNode(*ternary->condition, ir::ValueType::Bool, EnumDomain::None);
            if (cond_type != ir::ValueType::Bool) {
                lowerer_.Error(scope_.module_id, expr.span, "Ternary condition must be bool");
            }
            const ir::ValueType then_type = EmitNode(*ternary->then_expr, expected, enum_domain);
            const ir::ValueType else_type = EmitNode(*ternary->else_expr, expected, enum_domain);
            if (then_type != else_type) {
                lowerer_.Error(scope_.module_id, expr.span,
                               "Ternary branches must have matching types");
            }
            PushOp({ir::ExprOpCode::Select, 0, 0, 0.0}, -2);
            return then_type;
        }

        if (const auto *interp = std::get_if<StringInterpExpr>(&expr.data)) {
            return EmitStringInterp(*interp);
        }

        if (const auto *call = std::get_if<CallExpr>(&expr.data)) {
            return EmitBuiltinCall(*call, expr.span);
        }

        lowerer_.Error(scope_.module_id, expr.span, "Unsupported expression form");
    }

    ir::ValueType EmitMember(const MemberExpr &member, compiler::SourceSpan span)
    {
        if (const auto *builtin = std::get_if<BuiltinRootExpr>(&member.object->data)) {
            if (builtin->root == BuiltinRoot::State) {
                if (!scope_.allow_global_state) {
                    lowerer_.Error(
                        scope_.module_id, span,
                        "Immutable components cannot read global 'state'; pass via props");
                }
                const auto it = lowerer_.SlotIds().find(member.member);
                if (it == lowerer_.SlotIds().end()) {
                    lowerer_.Error(scope_.module_id, span,
                                   "Unknown state field '" + member.member + "'");
                }
                const std::uint32_t slot_id = it->second;
                RecordSlot(slot_id);
                PushOp({ir::ExprOpCode::LoadSlot, slot_id, 0, 0.0}, 1);
                return lowerer_.Ir().slots[slot_id].type;
            }
        }

        if (const auto *ident = std::get_if<IdentExpr>(&member.object->data)) {
            if (!scope_.loop_var.empty() && ident->name == scope_.loop_var) {
                return EmitStructFieldAccess(scope_.loop_struct_layout, scope_.loop_source_slot,
                                             member.member, span);
            }

            if (const auto pit = scope_.params.find(ident->name); pit != scope_.params.end()) {
                if (pit->second.type == ir::ValueType::Struct) {
                    return EmitStructFieldAccess(pit->second.static_value.u32_a,
                                                 pit->second.static_value.u32_b, member.member,
                                                 span);
                }
            }
        }

        lowerer_.Error(scope_.module_id, span,
                       "Cannot resolve member access '." + member.member + "'");
    }

    ir::ValueType EmitStructFieldAccess(std::uint32_t layout_id, std::uint32_t source_slot,
                                        std::string_view field_name, compiler::SourceSpan span)
    {
        if (layout_id >= lowerer_.Ir().struct_layouts.size()) {
            lowerer_.Error(scope_.module_id, span, "Invalid struct layout in field access");
        }

        const auto &layout = lowerer_.Ir().struct_layouts[layout_id];
        for (std::uint32_t i = 0; i < layout.fields.count; ++i) {
            const auto &field = lowerer_.Ir().struct_fields[layout.fields.offset + i];
            if (lowerer_.Ir().String(field.name) == field_name) {
                uses_item_field_ = true;
                if (source_slot != ir::kInvalidIndex) {
                    RecordSlot(source_slot);
                }
                PushOp({ir::ExprOpCode::LoadItemField, layout_id, i, 0.0}, 1);
                return field.type;
            }
        }

        lowerer_.Error(scope_.module_id, span,
                       "Struct '" + std::string(lowerer_.Ir().String(layout.name)) +
                           "' has no field '" + std::string(field_name) + "'");
    }

    ir::ValueType EmitBinary(const BinaryExpr &bin, compiler::SourceSpan span)
    {
        const ir::ValueType lhs_type = EmitNode(*bin.lhs, std::nullopt, EnumDomain::None);
        const ir::ValueType rhs_type = EmitNode(*bin.rhs, std::nullopt, EnumDomain::None);

        if (bin.op == BinaryOp::And || bin.op == BinaryOp::Or) {
            if (lhs_type != ir::ValueType::Bool || rhs_type != ir::ValueType::Bool) {
                lowerer_.Error(scope_.module_id, span, "Logical operator requires bool operands");
            }
            PushOp({bin.op == BinaryOp::And ? ir::ExprOpCode::And : ir::ExprOpCode::Or, 0, 0, 0.0},
                   -1);
            return ir::ValueType::Bool;
        }

        if (bin.op == BinaryOp::Eq || bin.op == BinaryOp::Ne) {
            if (lhs_type != rhs_type) {
                lowerer_.Error(scope_.module_id, span, "Equality operator requires matching types");
            }
            PushOp({bin.op == BinaryOp::Eq ? ir::ExprOpCode::Eq : ir::ExprOpCode::Ne, 0, 0, 0.0},
                   -1);
            return ir::ValueType::Bool;
        }

        if (lhs_type != ir::ValueType::Number || rhs_type != ir::ValueType::Number) {
            lowerer_.Error(scope_.module_id, span,
                           "Arithmetic/comparison operator requires numeric operands");
        }

        constexpr std::array<std::pair<BinaryOp, ir::ExprOpCode>, 9> kNumOps = {{
            {BinaryOp::Lt, ir::ExprOpCode::Lt},
            {BinaryOp::Le, ir::ExprOpCode::Le},
            {BinaryOp::Gt, ir::ExprOpCode::Gt},
            {BinaryOp::Ge, ir::ExprOpCode::Ge},
            {BinaryOp::Add, ir::ExprOpCode::Add},
            {BinaryOp::Sub, ir::ExprOpCode::Sub},
            {BinaryOp::Mul, ir::ExprOpCode::Mul},
            {BinaryOp::Div, ir::ExprOpCode::Div},
            {BinaryOp::Mod, ir::ExprOpCode::Mod},
        }};

        for (const auto &[op, code] : kNumOps) {
            if (op == bin.op) {
                PushOp({code, 0, 0, 0.0}, -1);
                const bool is_cmp = bin.op == BinaryOp::Lt || bin.op == BinaryOp::Le ||
                                    bin.op == BinaryOp::Gt || bin.op == BinaryOp::Ge;
                return is_cmp ? ir::ValueType::Bool : ir::ValueType::Number;
            }
        }

        lowerer_.Error(scope_.module_id, span, "Unsupported binary operator");
    }

    ir::ValueType EmitStringInterp(const StringInterpExpr &interp)
    {
        std::uint32_t segment_count = 0;

        for (std::size_t i = 0; i < interp.literals.size(); ++i) {
            if (!interp.literals[i].empty()) {
                const auto slice = lowerer_.InternString(interp.literals[i]);
                PushOp({ir::ExprOpCode::PushString, slice.offset, slice.length, 0.0}, 1);
                ++segment_count;
            }
            if (i < interp.parts.size()) {
                const ir::ValueType part_type =
                    EmitNode(*interp.parts[i], std::nullopt, EnumDomain::None);
                if (part_type != ir::ValueType::String) {
                    PushOp(
                        {ir::ExprOpCode::ToString, static_cast<std::uint32_t>(part_type), 0, 0.0},
                        0);
                }
                ++segment_count;
            }
        }

        if (segment_count == 0) {
            const auto empty = lowerer_.InternString("");
            PushOp({ir::ExprOpCode::PushString, empty.offset, empty.length, 0.0}, 1);
            return ir::ValueType::String;
        }

        if (segment_count > 1) {
            PushOp({ir::ExprOpCode::Concat, segment_count, 0, 0.0},
                   -static_cast<int>(segment_count - 1U));
        }
        return ir::ValueType::String;
    }

    ir::ValueType EmitBuiltinCall(const CallExpr &call, compiler::SourceSpan span)
    {
        const auto *ident = std::get_if<IdentExpr>(&call.callee->data);
        if (!ident) {
            lowerer_.Error(
                scope_.module_id, span,
                "Only pure builtin functions or 'actions.<name>(...)' calls are allowed");
        }
        const BuiltinExprSpec *spec = FindBuiltinExprSpec(ident->name);
        if (!spec) {
            lowerer_.Error(scope_.module_id, span,
                           "Unknown builtin function '" + ident->name + "'");
        }
        const std::size_t argc = call.args.size();
        if (argc < spec->min_args || argc > spec->max_args) {
            lowerer_.Error(scope_.module_id, span,
                           "Builtin '" + ident->name + "' argument count mismatch");
        }
        for (std::size_t i = 0; i < argc; ++i) {
            if (spec->fn == ir::BuiltinFn::Alpha && i == 0 &&
                std::holds_alternative<ThemeTokenExpr>(call.args[i]->data)) {
                lowerer_.Error(scope_.module_id, call.args[i]->span,
                               "alpha() requires a literal or dynamic Color value, not a @token");
            }
            const ir::ValueType expected = spec->arg_types[i];
            const std::optional<ir::ValueType> hint =
                expected == ir::ValueType::Void ? std::nullopt : std::optional(expected);
            const ir::ValueType actual = EmitNode(*call.args[i], hint, EnumDomain::None);
            if (expected != ir::ValueType::Void && actual != expected) {
                lowerer_.Error(scope_.module_id, call.args[i]->span,
                               "Type mismatch in argument " + std::to_string(i + 1U) +
                                   " of builtin '" + ident->name + "'");
            }
        }
        PushOp({ir::ExprOpCode::CallBuiltin, static_cast<std::uint32_t>(spec->fn),
                static_cast<std::uint32_t>(argc), 0.0},
               1 - static_cast<int>(argc));
        return spec->return_type;
    }

    IrLowerer &lowerer_;
    const EvalScope &scope_;
    std::uint16_t stack_depth_{0};
    std::uint16_t max_stack_{0};
    bool uses_theme_{false};
    bool uses_item_field_{false};
    std::vector<std::uint32_t> touched_slots_;
};

} // namespace

BoundExpr IrLowerer::CompileExpr(const Expr &expr, const EvalScope &scope,
                                 std::optional<ir::ValueType> expected_type, EnumDomain enum_domain)
{
    ExprEmitter emitter(*this, scope);
    return emitter.Compile(expr, expected_type, enum_domain);
}

std::uint32_t IrLowerer::MaterializeBoundExpr(const BoundExpr &expr)
{
    if (!expr.is_static) {
        return expr.expr_index;
    }

    const std::uint32_t start_op = static_cast<std::uint32_t>(ir_.expr_ops.size());
    ir::ExprOp push_op;
    if (expr.static_value.kind == ir::ValueKind::Number) {
        push_op = {ir::ExprOpCode::PushNumber, 0, 0, expr.static_value.number_value};
    } else if (expr.static_value.kind == ir::ValueKind::Bool) {
        push_op = {ir::ExprOpCode::PushBool, expr.static_value.u32_a, 0, 0.0};
    } else if (expr.static_value.kind == ir::ValueKind::Color) {
        push_op = {ir::ExprOpCode::PushColor, expr.static_value.u32_a, 0, 0.0};
    } else {
        push_op = {ir::ExprOpCode::PushString, expr.static_value.u32_a, expr.static_value.u32_b,
                   0.0};
    }
    ir_.expr_ops.push_back(push_op);
    const std::uint32_t expr_id = static_cast<std::uint32_t>(ir_.exprs.size());
    ir_.exprs.push_back({{start_op, 1U}, expr.type, 1U, 1U});
    return expr_id;
}

std::uint32_t IrLowerer::RegisterActionCall(const CallExpr &call, const EvalScope &scope,
                                            compiler::SourceSpan span)
{
    const auto *member = std::get_if<MemberExpr>(&call.callee->data);
    const auto *root_builtin =
        member ? std::get_if<BuiltinRootExpr>(&member->object->data) : nullptr;
    if (!root_builtin || root_builtin->root != BuiltinRoot::Actions) {
        Error(scope.module_id, span, "Only 'actions.<name>(...)' calls are allowed");
    }
    if (!scope.allow_global_state) {
        Error(scope.module_id, span,
              "Immutable components cannot reference 'actions' directly; pass ActionRef via props");
    }

    const auto it = action_ids_.find(member->member);
    if (it == action_ids_.end()) {
        Error(scope.module_id, span, "Unknown action '" + member->member + "'");
    }

    const std::uint32_t action_id = it->second;
    const auto &action_desc = ir_.actions[action_id];
    const auto last_param_type =
        action_desc.params.count > 0
            ? ir_.action_params[action_desc.params.offset + action_desc.params.count - 1].type
            : ir::ValueType::Void;
    const bool allow_implicit_control_value =
        call.args.size() + 1 == action_desc.params.count &&
        (last_param_type == ir::ValueType::String || last_param_type == ir::ValueType::Number ||
         last_param_type == ir::ValueType::Bool);

    if (call.args.size() != action_desc.params.count && !allow_implicit_control_value) {
        Error(scope.module_id, span, "Action '" + member->member + "' argument count mismatch");
    }

    const std::uint32_t args_offset = static_cast<std::uint32_t>(ir_.action_arg_exprs.size());
    for (std::size_t i = 0; i < call.args.size(); ++i) {
        const auto expected = ir_.action_params[action_desc.params.offset + i].type;
        const BoundExpr arg = CompileExpr(*call.args[i], scope, expected);
        ir_.action_arg_exprs.push_back(MaterializeBoundExpr(arg));
    }

    const std::uint32_t call_id = static_cast<std::uint32_t>(ir_.action_calls.size());
    ir_.action_calls.push_back(
        {action_id, {args_offset, static_cast<std::uint32_t>(call.args.size())}});
    return call_id;
}

std::uint32_t IrLowerer::RegisterLocalMutation(const LocalMutationExpr &mutation,
                                               const EvalScope &scope, compiler::SourceSpan span)
{
    if (!scope.allow_global_state) {
        Error(scope.module_id, span, "Immutable components cannot mutate state directly");
    }

    const auto it = slot_ids_.find(mutation.target_slot);
    if (it == slot_ids_.end()) {
        Error(scope.module_id, span, "Unknown state slot '" + mutation.target_slot + "'");
    }

    const std::uint32_t slot_id = it->second;
    const auto &slot = ir_.slots[slot_id];
    if (!slot.is_local) {
        Error(scope.module_id, span,
              "Only 'local' state fields may be mutated with 'set'/'toggle': " +
                  mutation.target_slot);
    }

    std::uint32_t expr_index = ir::kInvalidIndex;
    if (mutation.kind == ir::LocalMutationKind::Toggle) {
        if (slot.type != ir::ValueType::Bool) {
            Error(scope.module_id, span, "'toggle' requires a bool local state slot");
        }
    } else {
        const BoundExpr val = CompileExpr(*mutation.value, scope, slot.type);
        expr_index = MaterializeBoundExpr(val);
    }

    const std::uint32_t mutation_id = static_cast<std::uint32_t>(ir_.local_mutations.size());
    ir_.local_mutations.push_back({mutation.kind, slot_id, expr_index});
    return mutation_id;
}

} // namespace prism::lumen
