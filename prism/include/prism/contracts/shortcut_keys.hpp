#pragma once

#include <cstdint>

namespace prism::contracts {

inline constexpr std::uint32_t kShortcutModShift = 1U << 0;
inline constexpr std::uint32_t kShortcutModCtrl = 1U << 1;
inline constexpr std::uint32_t kShortcutModAlt = 1U << 2;
inline constexpr std::uint32_t kShortcutModSuper = 1U << 3;
inline constexpr std::uint32_t kShortcutModMask = 0x0FU;

// Standard XKB keysym constants shared across compositor, shell, and apps.
inline constexpr std::uint32_t kKeySpace = 0x0020U;
inline constexpr std::uint32_t kKeyA = 0x0061U;
inline constexpr std::uint32_t kKeyD = 0x0064U;
inline constexpr std::uint32_t kKeyW = 0x0077U;
inline constexpr std::uint32_t kKeyAudioLowerVolume = 0x1008FF11U;
inline constexpr std::uint32_t kKeyAudioMute = 0x1008FF12U;
inline constexpr std::uint32_t kKeyAudioRaiseVolume = 0x1008FF13U;

} // namespace prism::contracts
