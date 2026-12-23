#pragma once

#include <cstdint>
#include <string>

namespace prism::shell_plugins {

struct NetworkStatus {
    bool online{false};
    bool wireless{false};
    std::string interface_name;
};

struct PowerStatus {
    bool has_battery{false};
    bool charging{false};
    int capacity_pct{100};
    std::string status_text{"AC Power"};
};

NetworkStatus ProbeNetwork();
PowerStatus ProbePower();
std::string FormatUptime(std::uint64_t uptime_sec);
std::string FormatMemoryUsage(std::uint64_t available_kb, std::uint64_t total_kb);

} // namespace prism::shell_plugins
