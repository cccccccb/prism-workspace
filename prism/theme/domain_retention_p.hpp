#pragma once
#include "../runtime/retained_bytes_p.hpp"
#include "prism/contracts/theme.hpp"

namespace prism::runtime::retained_detail {
inline std::uint64_t Motion(const contracts::MotionSet &motion) noexcept
{
    auto bytes = Text(motion.id) + Storage(motion.transitions) + Storage(motion.choreographies);
    for (const auto &transition : motion.transitions) {
        bytes += Text(transition.name);
    }
    for (const auto &choreo : motion.choreographies) {
        bytes += Text(choreo.name);
    }
    return bytes;
}

inline std::uint64_t Appearance(const contracts::ThemeSnapshot &theme) noexcept
{
    auto bytes = Text(theme.id) + Text(theme.name) + Text(theme.color_scheme) +
                 Text(theme.icon_theme) + Storage(theme.numbers) + Storage(theme.colors) +
                 Storage(theme.strings) + Storage(theme.gradients) + Storage(theme.materials) +
                 Motion(theme.motion);
    for (const auto &number : theme.numbers) {
        bytes += Text(number.name);
    }
    for (const auto &color : theme.colors) {
        bytes += Text(color.name);
    }
    for (const auto &str : theme.strings) {
        bytes += Text(str.name) + Text(str.value);
    }
    for (const auto &gradient : theme.gradients) {
        bytes += Text(gradient.name) + Storage(gradient.value.stops);
    }
    for (const auto &material : theme.materials) {
        bytes += Text(material.name);
    }
    return bytes;
}
} // namespace prism::runtime::retained_detail
