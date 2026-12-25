#pragma once
#include "prism/contracts/launch.hpp"
#include "prism/contracts/layer_surface.hpp"
#include <array>
#include <cstdint>
#include <string>

namespace prism::launch {
using LaunchToken = std::array<std::uint8_t, 32>;

// Internal launcher/WM registration record. Never accepted through the public
// Launch API; session identity, PID and WM capability bits come strictly from
// trusted launcher authorization.
struct LaunchPermit {
    std::uint64_t session{};
    contracts::RequestId request;
    contracts::InstanceId instance;
    std::uint32_t pid{};
    std::uint32_t wm_capabilities{};
    LaunchToken token{};
    std::uint64_t expires_ns{}; // Compositor's monotonic clock.
    std::uint32_t target_slot_id{};
    std::string target_workspace;

    constexpr bool HasWmCapability(contracts::WmCapabilityFlags flag) const noexcept
    {
        return contracts::HasWmCapability(wm_capabilities, flag);
    }
};
} // namespace prism::launch
