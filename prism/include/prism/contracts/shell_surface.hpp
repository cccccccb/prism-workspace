#pragma once

#include <cstdint>
#include <string_view>

namespace prism::contracts {

enum class SurfaceLayer : std::uint8_t {
    Background = 0,
    Normal = 1,
    Chrome = 2,
    Overlay = 3,
};

enum class ShellAnchor : std::uint8_t {
    None = 0,
    Top = 1U << 0U,
    Bottom = 1U << 1U,
    Left = 1U << 2U,
    Right = 1U << 3U,
};

inline constexpr std::uint8_t kShellAnchorMask =
    static_cast<std::uint8_t>(ShellAnchor::Top) | static_cast<std::uint8_t>(ShellAnchor::Bottom) |
    static_cast<std::uint8_t>(ShellAnchor::Left) | static_cast<std::uint8_t>(ShellAnchor::Right);

enum class ShellExclusiveEdge : std::uint8_t {
    None = 0,
    Top = 1,
    Bottom = 2,
    Left = 3,
    Right = 4,
};

enum class ShellPolicyFlags : std::uint32_t {
    None = 0,
    HideInFullscreen = 1U << 0U,
    HideInImmersive = 1U << 1U,
    RecoveryReveal = 1U << 2U,
    LayoutControl = 1U << 3U,
    WorkspaceControl = 1U << 4U,
    MenuAnchor = 1U << 5U,
    NoFocus = 1U << 6U,
    SingletonSlot = 1U << 7U,
};

inline constexpr std::uint32_t kShellPolicyMask = (1U << 8U) - 1U;

struct ShellSurfaceSpec {
    std::uint64_t slot_key{};
    SurfaceLayer layer{SurfaceLayer::Normal};
    std::uint8_t anchor{};
    ShellExclusiveEdge exclusive_edge{ShellExclusiveEdge::None};
    std::uint16_t width{};
    std::uint16_t height{};
    std::uint16_t exclusive_thickness{};
    std::uint32_t policies{};

    constexpr bool IsShell() const noexcept
    {
        return slot_key != 0U && layer != SurfaceLayer::Normal;
    }

    constexpr bool HasPolicy(ShellPolicyFlags flag) const noexcept
    {
        return (policies & static_cast<std::uint32_t>(flag)) != 0U;
    }

    constexpr bool HasAnchor(ShellAnchor edge) const noexcept
    {
        return (anchor & static_cast<std::uint8_t>(edge)) != 0U;
    }

    constexpr bool operator==(const ShellSurfaceSpec &) const noexcept = default;
};

constexpr std::uint64_t ComputeShellSlotKey(std::string_view slot_name) noexcept
{
    if (slot_name.empty()) {
        return 0U;
    }
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char ch : slot_name) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ULL;
    }
    return hash == 0U ? 1ULL : hash;
}

constexpr bool ValidShellSurfaceSpec(const ShellSurfaceSpec &spec) noexcept
{
    if (static_cast<std::uint8_t>(spec.layer) > static_cast<std::uint8_t>(SurfaceLayer::Overlay) ||
        (spec.anchor & ~kShellAnchorMask) != 0U ||
        static_cast<std::uint8_t>(spec.exclusive_edge) >
            static_cast<std::uint8_t>(ShellExclusiveEdge::Right) ||
        (spec.policies & ~kShellPolicyMask) != 0U) {
        return false;
    }
    if (!spec.IsShell()) {
        return spec.slot_key == 0U && spec.layer == SurfaceLayer::Normal && spec.anchor == 0U &&
               spec.exclusive_edge == ShellExclusiveEdge::None && spec.width == 0U &&
               spec.height == 0U && spec.exclusive_thickness == 0U && spec.policies == 0U;
    }
    if (spec.exclusive_edge == ShellExclusiveEdge::None && spec.exclusive_thickness != 0U) {
        return false;
    }
    return true;
}

} // namespace prism::contracts
