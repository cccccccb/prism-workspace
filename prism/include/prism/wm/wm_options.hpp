#pragma once

#include "prism/wm/render_policy.hpp"

#include <optional>
#include <span>
#include <string_view>

namespace prism::wm {
struct WmOptions {
    int control_fd{-1};
    int parent_pid{};
    WlrServerConfig rendering;
};

std::optional<WmOptions> ParseWmOptions(std::span<const std::string_view> arguments);
} // namespace prism::wm
