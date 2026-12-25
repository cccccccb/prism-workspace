#pragma once

#include "prism/runtime/event_binding.hpp"
#include "prism/runtime/property.hpp"
#include "prism/ui/reactive_schema.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace prism::runtime {

using ui::HasSignalDomain;
using ui::kMaxReactiveBehaviorsPerNode;
using ui::kMaxReactiveChannels;
using ui::kMaxReactiveLocals;
using ui::kMaxReactiveOps;
using ui::kMaxReactiveParams;
using ui::kMaxReactiveRefs;
using ui::kMaxReactiveStack;
using ui::kSignalKindCount;
using ui::ReactiveMathFn;
using ui::ReactiveOpCode;
using ui::ReactivePropKind;
using ui::ReactiveTargetKind;
using ui::SignalDomain;
using ui::SignalDomainBit;
using ui::SignalDomainMask;
using ui::SignalDomainOf;
using ui::SignalKind;
using ui::SignalScope;

struct ReactiveOp {
    ReactiveOpCode opcode{ReactiveOpCode::PushConst};
    std::uint16_t arg_a{0};
    std::uint16_t arg_b{0};
    double imm{0.0};

    bool operator==(const ReactiveOp &) const = default;
};

struct ReactiveExpr {
    std::vector<ReactiveOp> ops;
    std::uint16_t max_stack{0};
    std::uint8_t local_count{0};
    SignalDomainMask domains{0};

    bool Empty() const noexcept
    {
        return ops.empty();
    }

    bool operator==(const ReactiveExpr &) const = default;
};

struct ReactivePropTarget {
    ReactivePropKind kind{ReactivePropKind::DslProperty};
    DslProperty property{DslProperty::Opacity};

    constexpr bool AffectsLayout() const noexcept
    {
        return ui::ReactivePropAffectsLayout(kind, property);
    }

    bool operator==(const ReactivePropTarget &) const = default;
};

struct ReactiveChannelSpec {
    std::string name;
    ReactiveExpr target_expr;
    std::string motion;
    double follow_ratio{0.0};
    double follow_damping{0.96};
    std::optional<ReactiveExpr> snap_on_rising_expr;

    bool operator==(const ReactiveChannelSpec &) const = default;
};

struct ReactiveBindingSpec {
    ReactiveTargetKind target_kind{ReactiveTargetKind::Self};
    ReactivePropTarget target_prop{};
    ReactiveExpr value_expr;
    std::optional<ReactiveExpr> where_expr;

    bool operator==(const ReactiveBindingSpec &) const = default;
};

struct ReactiveWatchSpec {
    ReactiveExpr condition_expr;
    EventBinding action;

    bool operator==(const ReactiveWatchSpec &) const = default;
};

struct ReactiveBehaviorSpec {
    std::string name;
    std::vector<double> params;
    std::vector<std::uint64_t> ref_source_keys;
    std::vector<ReactiveChannelSpec> channels;
    std::vector<ReactiveBindingSpec> bindings;
    std::vector<ReactiveWatchSpec> watches;
    // Optional hysteresis margin for engaged pointer tracking (derived from
    // behavior presentation range so lifted/scaled elements stay interactive).
    double engaged_pad_cross_neg{0.0};
    double engaged_pad_cross_pos{0.0};
    double engaged_pad_main{0.0};

    bool Active() const noexcept
    {
        return !bindings.empty() || !watches.empty();
    }

    bool operator==(const ReactiveBehaviorSpec &) const = default;
};

struct SignalFrame {
    std::array<double, kSignalKindCount> values{};

    double Get(SignalKind kind) const noexcept
    {
        const auto idx = static_cast<std::size_t>(kind);
        return idx < kSignalKindCount ? values[idx] : 0.0;
    }

    void Set(SignalKind kind, double value) noexcept
    {
        const auto idx = static_cast<std::size_t>(kind);
        if (idx < kSignalKindCount) {
            values[idx] = value;
        }
    }
};

} // namespace prism::runtime
