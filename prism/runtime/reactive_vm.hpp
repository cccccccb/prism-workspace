#pragma once

#include "prism/runtime/reactive_signal.hpp"

#include <span>
#include <string>

namespace prism::runtime {

struct ReactiveEvalContext {
    const SignalFrame *self{nullptr};
    const SignalFrame *parent{nullptr};
    const SignalFrame *child{nullptr};
    std::span<const SignalFrame> refs;
    std::span<const double> channels;
    std::span<const double> params;
};

// Zero-allocation pure scalar bytecode evaluator for 60-120 Hz Scene hot paths.
// All operands and results are finite IEEE-754 doubles (NaN/Inf sanitized to 0).
double EvaluateReactiveExpr(const ReactiveExpr &expr, const ReactiveEvalContext &ctx) noexcept;

// Static verifier enforcing step/stack/index bounds and the Rest-vs-Live
// anti-oscillation invariant (layout-affecting bindings cannot depend on Live
// layout geometry directly or transitively through channels).
bool ValidateReactiveExpr(const ReactiveExpr &expr, std::size_t channel_count,
                          std::size_t param_count, std::size_t ref_count,
                          SignalDomainMask *out_domains = nullptr,
                          std::string *out_error = nullptr);

bool ValidateReactiveBehavior(const ReactiveBehaviorSpec &spec, std::string *out_error = nullptr);

} // namespace prism::runtime
