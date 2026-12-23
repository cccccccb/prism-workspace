#pragma once

#include <cstdint>
#include <string>

namespace prism::shell_plugins {

struct WmStatusSnapshot {
    bool connected{false};
    bool ai_active{false};
    std::string ai_activity_label;
    std::string theme_id;
    std::string color_scheme;
    std::string motion_id;
    std::uint32_t window_count{0};
    std::uint32_t workspace_count{0};
};

WmStatusSnapshot QueryWmStatus();

} // namespace prism::shell_plugins
