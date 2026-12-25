#pragma once

#include "prism/ui/ui_prop_schema.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string_view>

namespace prism::ui {

inline constexpr std::size_t kMaxReactiveOps = 64U;
inline constexpr std::size_t kMaxReactiveStack = 32U;
inline constexpr std::size_t kMaxReactiveLocals = 16U;
inline constexpr std::size_t kMaxReactiveChannels = 16U;
inline constexpr std::size_t kMaxReactiveParams = 16U;
inline constexpr std::size_t kMaxReactiveRefs = 16U;
inline constexpr std::size_t kMaxReactiveBehaviorsPerNode = 16U;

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

    // Scroll & normalized viewport signals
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

struct SignalPathEntry {
    std::string_view path;
    SignalKind kind;
};

// Public Lumen DSL signal vocabulary (intentionally omits raw viewportWidth/viewportHeight
// to enforce Wayland BSP viewport-size encapsulation).
inline constexpr std::array<SignalPathEntry, 29> kSignalPathTable = {{
    {"pointer.inside", SignalKind::PointerInside},
    {"pointer.localX", SignalKind::PointerLocalX},
    {"pointer.localY", SignalKind::PointerLocalY},
    {"pointer.restAxis", SignalKind::PointerRestMain},
    {"pointer.restMain", SignalKind::PointerRestMain},
    {"pointer.restCross", SignalKind::PointerRestCross},
    {"pointer.pressed", SignalKind::PointerPressed},
    {"hovered", SignalKind::Hovered},
    {"pressed", SignalKind::Pressed},
    {"restX", SignalKind::RestX},
    {"restY", SignalKind::RestY},
    {"restWidth", SignalKind::RestWidth},
    {"restHeight", SignalKind::RestHeight},
    {"restMain", SignalKind::RestMain},
    {"restCross", SignalKind::RestCross},
    {"restCenter", SignalKind::RestCenterMain},
    {"restCenterMain", SignalKind::RestCenterMain},
    {"restCenterCross", SignalKind::RestCenterCross},
    {"containerRestMain", SignalKind::ContainerRestMain},
    {"index", SignalKind::ChildIndex},
    {"count", SignalKind::ChildCount},
    {"liveX", SignalKind::LiveX},
    {"liveY", SignalKind::LiveY},
    {"liveWidth", SignalKind::LiveWidth},
    {"liveHeight", SignalKind::LiveHeight},
    {"scrollOffset", SignalKind::ScrollOffset},
    {"scrollProgress", SignalKind::ScrollProgress},
    {"viewportProgressX", SignalKind::ViewportProgressX},
    {"viewportProgressY", SignalKind::ViewportProgressY},
}};

constexpr std::optional<SignalKind> FindSignalKind(std::string_view path) noexcept
{
    for (const auto &entry : kSignalPathTable) {
        if (entry.path == path) {
            return entry.kind;
        }
    }
    return std::nullopt;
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

constexpr std::uint8_t ExpectedReactiveMathArity(ReactiveMathFn fn) noexcept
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

struct ReactiveMathEntry {
    std::string_view name;
    ReactiveMathFn fn;
};

inline constexpr std::array<ReactiveMathEntry, static_cast<std::size_t>(ReactiveMathFn::Count)>
    kReactiveMathTable = {{
        {"min", ReactiveMathFn::Min},
        {"max", ReactiveMathFn::Max},
        {"clamp", ReactiveMathFn::Clamp},
        {"abs", ReactiveMathFn::Abs},
        {"round", ReactiveMathFn::Round},
        {"floor", ReactiveMathFn::Floor},
        {"ceil", ReactiveMathFn::Ceil},
        {"sin", ReactiveMathFn::Sin},
        {"cos", ReactiveMathFn::Cos},
        {"tan", ReactiveMathFn::Tan},
        {"sqrt", ReactiveMathFn::Sqrt},
        {"pow", ReactiveMathFn::Pow},
        {"exp", ReactiveMathFn::Exp},
        {"lerp", ReactiveMathFn::Lerp},
        {"smoothstep", ReactiveMathFn::Smoothstep},
        {"remap", ReactiveMathFn::Remap},
        {"sign", ReactiveMathFn::Sign},
    }};

constexpr std::optional<ReactiveMathFn> FindReactiveMathFn(std::string_view name) noexcept
{
    for (const auto &entry : kReactiveMathTable) {
        if (entry.name == name) {
            return entry.fn;
        }
    }
    return std::nullopt;
}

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
    Count,
};

enum class ReactiveTargetKind : std::uint8_t {
    Self = 0,
    Child = 1,
};

enum class ReactivePropKind : std::uint8_t {
    DslProperty = 0,
    AxisLayoutScale = 1,
};

enum class ReactiveWatchEventKind : std::uint8_t {
    None = 0,
    ActionCall = 1,
    LocalMutation = 2,
};

inline constexpr std::string_view kAxisLayoutScalePropName = "layoutMainScale";
inline constexpr std::string_view kSelfScopeName = "self";
inline constexpr std::string_view kParentScopeName = "parent";
inline constexpr std::string_view kRefScopeName = "ref";
inline constexpr std::string_view kChildrenPropName = "children";

struct MathConstantEntry {
    std::string_view name;
    double value;
};

inline constexpr std::array<MathConstantEntry, 2> kMathConstants = {{
    {"PI", std::numbers::pi},
    {"TAU", 2.0 * std::numbers::pi},
}};

constexpr std::optional<double> FindMathConstant(std::string_view name) noexcept
{
    for (const auto &entry : kMathConstants) {
        if (entry.name == name) {
            return entry.value;
        }
    }
    return std::nullopt;
}

constexpr bool ReactivePropAffectsLayout(ReactivePropKind kind, PropId prop) noexcept
{
    if (kind == ReactivePropKind::AxisLayoutScale) {
        return true;
    }
    const auto idx = static_cast<std::size_t>(prop);
    return idx < kPropCount && HasDirty(MetaOf(prop).dirty, DirtyFlags::Layout);
}

} // namespace prism::ui
