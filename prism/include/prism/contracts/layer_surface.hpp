#pragma once

#include <cstdint>
#include <string>

namespace prism::contracts {

// Matches zwlr_layer_shell_v1_layer values 1:1.
enum class LayerPlane : std::uint8_t {
    Background = 0,
    Bottom = 1,
    Top = 2,
    Overlay = 3,
};

// Matches zwlr_layer_surface_v1_anchor bitmask values 1:1.
enum class LayerAnchor : std::uint8_t {
    None = 0,
    Top = 1U << 0U,
    Bottom = 1U << 1U,
    Left = 1U << 2U,
    Right = 1U << 3U,
};

inline constexpr std::uint8_t kLayerAnchorMask =
    static_cast<std::uint8_t>(LayerAnchor::Top) | static_cast<std::uint8_t>(LayerAnchor::Bottom) |
    static_cast<std::uint8_t>(LayerAnchor::Left) | static_cast<std::uint8_t>(LayerAnchor::Right);

// Matches zwlr_layer_surface_v1_keyboard_interactivity values 1:1.
enum class LayerKeyboardMode : std::uint8_t {
    None = 0,
    Exclusive = 1,
    OnDemand = 2,
};

// Client-side configuration submitted directly to zwlr_layer_shell_v1.
struct LayerSurfaceConfig {
    std::string namespace_name;
    LayerPlane layer{LayerPlane::Top};
    std::uint8_t anchor{};
    std::int32_t exclusive_zone{0};
    std::uint32_t width{};
    std::uint32_t height{};
    std::int32_t margin_top{};
    std::int32_t margin_right{};
    std::int32_t margin_bottom{};
    std::int32_t margin_left{};
    LayerKeyboardMode keyboard_mode{LayerKeyboardMode::None};

    constexpr bool HasAnchor(LayerAnchor edge) const noexcept
    {
        return (anchor & static_cast<std::uint8_t>(edge)) != 0U;
    }

    bool operator==(const LayerSurfaceConfig &) const noexcept = default;
};

// Privileged Wayland / compositor capability bits granted by launcher to WM per PID.
enum class WmCapabilityFlags : std::uint32_t {
    None = 0,
    LayerSurface = 1U << 0U,
    LayoutControl = 1U << 1U,
    WorkspaceControl = 1U << 2U,
};

inline constexpr std::uint32_t kWmCapabilityMask = (1U << 3U) - 1U;

constexpr bool HasWmCapability(std::uint32_t mask, WmCapabilityFlags flag) noexcept
{
    return (mask & static_cast<std::uint32_t>(flag)) != 0U;
}

constexpr bool ValidWmCapabilities(std::uint32_t mask) noexcept
{
    return (mask & ~kWmCapabilityMask) == 0U;
}

} // namespace prism::contracts
