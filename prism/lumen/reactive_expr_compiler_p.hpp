#pragma once

#include "lowerer_p.hpp"

#include "prism/ui/reactive_schema.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::lumen::detail {

struct ActionParamBinding {
    ui::ReactiveWatchEventKind kind{ui::ReactiveWatchEventKind::None};
    std::uint32_t target_id{ir::kInvalidIndex};
};

struct BehaviorParamEnv {
    std::vector<double> numeric_values;
    std::unordered_map<std::string, std::uint16_t> numeric_slots;
    std::unordered_map<std::string, std::string> string_values;
    std::unordered_map<std::string, ActionParamBinding> action_values;
};

struct LetEntry {
    std::string name;
    const Expr *value{nullptr};
    compiler::SourceSpan span{};
};

struct RefAlloc {
    std::string name;
    compiler::SourceSpan span{};
};

double EvalStaticBehaviorNumber(const IrLowerer &lowerer, std::uint32_t module_id, const Expr &expr,
                                const BehaviorParamEnv &env);

std::string EvalStaticBehaviorString(const IrLowerer &lowerer, std::uint32_t module_id,
                                     const Expr &expr, const BehaviorParamEnv &env);

ui::SignalDomainMask ResolveTransitiveDomains(
    const std::vector<ir::ReactiveOpDesc> &ops_pool, const ir::ReactiveExprDesc &expr,
    const std::array<ui::SignalDomainMask, ui::kMaxReactiveChannels> &channel_domains,
    std::size_t channel_count) noexcept;

class ReactiveExprCompiler {
public:
    ReactiveExprCompiler(IrLowerer &lowerer, std::uint32_t module_id, const BehaviorParamEnv &env,
                         const std::unordered_map<std::string, std::uint16_t> &channels,
                         const std::vector<LetEntry> &lets, std::string_view child_var,
                         std::vector<RefAlloc> &refs);

    ir::ReactiveExprDesc Compile(const Expr &root_expr);

private:
    std::optional<std::size_t> FindLetBefore(std::string_view name, std::size_t limit) const;
    void CollectReferencedLets(const Expr &expr, std::size_t visible_limit,
                               std::vector<bool> &needed) const;
    void PushOp(const ir::ReactiveOpDesc &op, int stack_delta, compiler::SourceSpan span);
    std::uint16_t InternRefSlot(const std::string &name, compiler::SourceSpan span);
    void EmitExpr(const Expr &expr, std::size_t visible_let_limit,
                  const std::vector<std::optional<std::uint16_t>> &let_slots);

    IrLowerer &lowerer_;
    std::uint32_t module_id_{0};
    const BehaviorParamEnv &env_;
    const std::unordered_map<std::string, std::uint16_t> &channels_;
    const std::vector<LetEntry> &lets_;
    std::string_view child_var_;
    std::vector<RefAlloc> &refs_;

    std::vector<ir::ReactiveOpDesc> ops_;
    int stack_depth_{0};
    int max_stack_{0};
    ui::SignalDomainMask domains_{0U};
};

} // namespace prism::lumen::detail
