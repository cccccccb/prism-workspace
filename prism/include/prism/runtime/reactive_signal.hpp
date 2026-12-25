#pragma once

#include "prism/runtime/event_binding.hpp"
#include "prism/runtime/property.hpp"
#include "prism/ui/ui_prop_schema.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::runtime {

inline constexpr std::size_t kMaxReactiveOps = 64U;
inline constexpr std::size_t kMaxReactiveStack = 32U;
inline constexpr std::size_t kMaxReactiveLocals = 16U;
inline constexpr std::size_t kMaxReactiveChannels = 16U;
inline constexpr std::size_t kMaxReactiveParams = 16U;
inline constexpr std::size_t kMaxReactiveRefs = 16U;

enum class SignalDomain : std::uint8_t {
    None = 0,
    Rest = 1U << 0U,
    Live = 1U << 1U,
    Input = 1U << 2U,
    Scroll = 1U << 3U,
    Channel = 1U << 4U,
    Param = 1U << 5U,
};

using SignalDomainMask = std::uint8_t;

constexpr SignalDomainMask SignalDomainBit(SignalDomain domain) noexcept
{
    return static_cast<SignalDomainMask>(domain);
}

constexpr bool HasSignalDomain(SignalDomainMask mask, SignalDomain domain) noexcept
{
    return (mask & SignalDomainBit(domain)) != 0U;
}

enum class SignalScope : std::uint8_t {
    Self = 0,
    Parent = 1,
    Child = 2,
    Ref = 3,
};

enum class SignalKind : std::uint8_t {
    // Pointer & interaction signals (Input / Rest-space mapped)
    PointerInside = 0,
    PointerLocalX,
    PointerLocalY,
    PointerRestMain,
    PointerRestCross,
    PointerPressed,
    Hovered,
    Pressed,

    // Rest-space geometry signals (safe for layout-affecting formulas)
    RestX,
    RestY,
    RestWidth,
    RestHeight,
    RestMain,
    RestCross,
    RestCenterMain,
    RestCenterCross,
    ContainerRestMain,
    ChildIndex,
    ChildCount,

    // Live-space geometry signals (paint-only; forbidden in layout-affecting formulas)
    LiveX,
    LiveY,
    LiveWidth,
    LiveHeight,

    // Scroll & viewport signals
    ScrollOffset,
    ScrollProgress,
    ViewportProgressX,
    ViewportProgressY,
    ViewportWidth,
    ViewportHeight,

    Count,
};

inline constexpr std::size_t kSignalKindCount = static_cast<std::size_t>(SignalKind::Count);

constexpr SignalDomain SignalDomainOf(SignalKind kind) noexcept
{
    switch (kind) {
    case SignalKind::PointerInside:
    case SignalKind::PointerLocalX:
    case SignalKind::PointerLocalY:
    case SignalKind::PointerPressed:
    case SignalKind::Hovered:
    case SignalKind::Pressed:
        return SignalDomain::Input;
    case SignalKind::PointerRestMain:
    case SignalKind::PointerRestCross:
    case SignalKind::RestX:
    case SignalKind::RestY:
    case SignalKind::RestWidth:
    case SignalKind::RestHeight:
    case SignalKind::RestMain:
    case SignalKind::RestCross:
    case SignalKind::RestCenterMain:
    case SignalKind::RestCenterCross:
    case SignalKind::ContainerRestMain:
    case SignalKind::ChildIndex:
    case SignalKind::ChildCount:
        return SignalDomain::Rest;
    case SignalKind::LiveX:
    case SignalKind::LiveY:
    case SignalKind::LiveWidth:
    case SignalKind::LiveHeight:
        return SignalDomain::Live;
    case SignalKind::ScrollOffset:
    case SignalKind::ScrollProgress:
    case SignalKind::ViewportProgressX:
    case SignalKind::ViewportProgressY:
    case SignalKind::ViewportWidth:
    case SignalKind::ViewportHeight:
        return SignalDomain::Scroll;
    case SignalKind::Count:
        return SignalDomain::None;
    }
    return SignalDomain::None;
}

enum class ReactiveMathFn : std::uint8_t {
    Min = 0,
    Max,
    Clamp,
    Abs,
    Round,
    Floor,
    Ceil,
    Sin,
    Cos,
    Tan,
    Sqrt,
    Pow,
    Exp,
    Lerp,
    Smoothstep,
    Remap,
    Sign,
    Count,
};

enum class ReactiveOpCode : std::uint8_t {
    PushConst = 0,
    LoadSignal,    // arg_a = SignalScope, arg_b = SignalKind
    LoadRefSignal, // arg_a = ref_slot,    arg_b = SignalKind
    LoadChannel,   // arg_a = channel_idx
    LoadParam,     // arg_a = param_idx
    LoadLocal,     // arg_a = local_idx
    StoreLocal,    // arg_a = local_idx
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Neg,
    Not,
    Lt,
    Le,
    Gt,
    Ge,
    Eq,
    Ne,
    And,
    Or,
    Select,   // pops false_val, true_val, cond
    CallMath, // arg_a = ReactiveMathFn, arg_b = argc
};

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

enum class ReactiveTargetKind : std::uint8_t {
    Self = 0,
    Child = 1,
};

enum class ReactivePropKind : std::uint8_t {
    DslProperty = 0,
    AxisLayoutScale = 1,
};

struct ReactivePropTarget {
    ReactivePropKind kind{ReactivePropKind::DslProperty};
    DslProperty property{DslProperty::Opacity};

    constexpr bool AffectsLayout() const noexcept
    {
        if (kind == ReactivePropKind::AxisLayoutScale) {
            return true;
        }
        return Has(ui::MetaOf(property).dirty, Dirty::Layout);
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
