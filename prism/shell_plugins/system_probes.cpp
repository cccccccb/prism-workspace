#include "system_probes.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace prism::shell_plugins {

namespace {

constexpr const char *kSysNetDir = "/sys/class/net";
constexpr const char *kSysPowerDir = "/sys/class/power_supply";

std::string ReadTrimmedLine(const std::filesystem::path &path)
{
    std::ifstream in(path);
    std::string line;
    if (!in || !std::getline(in, line)) {
        return {};
    }
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
        line.pop_back();
    }
    return line;
}

} // namespace

NetworkStatus ProbeNetwork()
{
    NetworkStatus out;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(kSysNetDir, ec)) {
        const std::string name = entry.path().filename().string();
        if (name == "lo" || name.starts_with("docker") || name.starts_with("veth") ||
            name.starts_with("br-")) {
            continue;
        }

        const std::string state = ReadTrimmedLine(entry.path() / "operstate");
        if (state != "up") {
            continue;
        }

        std::error_code wifi_ec;
        const bool is_wifi = std::filesystem::exists(entry.path() / "wireless", wifi_ec);
        out.online = true;
        out.interface_name = name;
        out.wireless = is_wifi;
        if (!is_wifi) {
            break;
        }
    }
    return out;
}

PowerStatus ProbePower()
{
    PowerStatus out;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(kSysPowerDir, ec)) {
        const std::string type = ReadTrimmedLine(entry.path() / "type");
        if (type != "Battery") {
            continue;
        }

        out.has_battery = true;
        const std::string cap_str = ReadTrimmedLine(entry.path() / "capacity");
        const std::string status = ReadTrimmedLine(entry.path() / "status");
        if (!cap_str.empty()) {
            try {
                out.capacity_pct = std::clamp(std::stoi(cap_str), 0, 100);
            } catch (...) {
                out.capacity_pct = 100;
            }
        }
        out.charging = (status == "Charging" || status == "Full");
        out.status_text = status.empty() ? "Battery" : status;
        break;
    }
    return out;
}

std::string FormatUptime(std::uint64_t uptime_sec)
{
    const std::uint64_t days = uptime_sec / 86400U;
    const std::uint64_t hours = (uptime_sec % 86400U) / 3600U;
    const std::uint64_t mins = (uptime_sec % 3600U) / 60U;

    if (days > 0U) {
        return std::to_string(days) + "d " + std::to_string(hours) + "h " + std::to_string(mins) +
               "m";
    }
    if (hours > 0U) {
        return std::to_string(hours) + "h " + std::to_string(mins) + "m";
    }
    return std::to_string(mins) + "m";
}

std::string FormatMemoryUsage(std::uint64_t available_kb, std::uint64_t total_kb)
{
    if (total_kb == 0U) {
        return "N/A";
    }
    const std::uint64_t used_kb = total_kb > available_kb ? (total_kb - available_kb) : 0U;
    const double used_gib = static_cast<double>(used_kb) / (1024.0 * 1024.0);
    const double total_gib = static_cast<double>(total_kb) / (1024.0 * 1024.0);
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.1f / %.1f GiB", used_gib, total_gib);
    return std::string(buf);
}

} // namespace prism::shell_plugins
