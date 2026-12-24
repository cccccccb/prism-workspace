#include "system_probes.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <string_view>
#include <unistd.h>

namespace prism::shell_plugins {

namespace {

constexpr const char *kSysNetDir = "/sys/class/net";
constexpr const char *kSysPowerDir = "/sys/class/power_supply";
constexpr const char *kSysBluetoothDir = "/sys/class/bluetooth";
constexpr const char *kSysRfkillDir = "/sys/class/rfkill";
constexpr const char *kSysBacklightDir = "/sys/class/backlight";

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

std::string LookupIpv4Address(std::string_view iface)
{
    ifaddrs *ifaddr = nullptr;
    if (::getifaddrs(&ifaddr) != 0 || !ifaddr) {
        return {};
    }
    std::string result;
    for (auto *ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
        if (!ifa->ifa_name || !ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if (iface == ifa->ifa_name) {
            char buf[INET_ADDRSTRLEN]{};
            const auto *sin = reinterpret_cast<const sockaddr_in *>(ifa->ifa_addr);
            if (::inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
                result = buf;
                break;
            }
        }
    }
    ::freeifaddrs(ifaddr);
    return result;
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
        out.ipv4_address = LookupIpv4Address(name);
        const std::string speed_str = ReadTrimmedLine(entry.path() / "speed");
        if (!speed_str.empty()) {
            try {
                const int speed = std::stoi(speed_str);
                if (speed > 0) {
                    out.link_speed_mbps = speed;
                }
            } catch (...) {
            }
        }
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

BluetoothStatus ProbeBluetooth()
{
    BluetoothStatus out;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(kSysBluetoothDir, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with("hci")) {
            out.available = true;
            out.adapter_name = name;
            out.powered = true;
            break;
        }
    }

    if (!out.available) {
        return out;
    }

    for (const auto &entry : std::filesystem::directory_iterator(kSysRfkillDir, ec)) {
        if (ReadTrimmedLine(entry.path() / "type") == "bluetooth") {
            const std::string soft = ReadTrimmedLine(entry.path() / "soft");
            const std::string hard = ReadTrimmedLine(entry.path() / "hard");
            if (soft == "1" || hard == "1") {
                out.powered = false;
            }
            break;
        }
    }
    return out;
}

BrightnessStatus ProbeBrightness()
{
    BrightnessStatus out;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(kSysBacklightDir, ec)) {
        const std::string cur_s = ReadTrimmedLine(entry.path() / "brightness");
        const std::string max_s = ReadTrimmedLine(entry.path() / "max_brightness");
        if (cur_s.empty() || max_s.empty()) {
            continue;
        }
        try {
            const int cur = std::stoi(cur_s);
            const int max_val = std::stoi(max_s);
            if (max_val > 0) {
                out.available = true;
                out.device_name = entry.path().filename().string();
                out.percent = std::clamp((cur * 100) / max_val, 5, 100);
                break;
            }
        } catch (...) {
            continue;
        }
    }
    return out;
}

bool SetBrightnessPct(int percent)
{
    const int clamped = std::clamp(percent, 5, 100);
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(kSysBacklightDir, ec)) {
        const std::string max_s = ReadTrimmedLine(entry.path() / "max_brightness");
        if (max_s.empty()) {
            continue;
        }
        try {
            const int max_val = std::stoi(max_s);
            if (max_val <= 0) {
                continue;
            }
            const int target = std::clamp((max_val * clamped) / 100, 1, max_val);
            std::ofstream out(entry.path() / "brightness");
            if (!out) {
                return false;
            }
            out << target << '\n';
            return out.good();
        } catch (...) {
            return false;
        }
    }
    return false;
}

bool RunSessionPowerAction(std::string_view action)
{
    if (const char *dry = std::getenv("PRISM_POWER_DRY_RUN"); dry && *dry == '1') {
        return true;
    }

    std::array<const char *, 4> argv{};
    if (action == "lock") {
        argv = {"loginctl", "lock-session", nullptr, nullptr};
    } else if (action == "logout") {
        argv = {"loginctl", "terminate-user", std::getenv("USER"), nullptr};
        if (!argv[2]) {
            return false;
        }
    } else if (action == "suspend") {
        argv = {"systemctl", "suspend", nullptr, nullptr};
    } else if (action == "reboot") {
        argv = {"systemctl", "reboot", nullptr, nullptr};
    } else if (action == "poweroff") {
        argv = {"systemctl", "poweroff", nullptr, nullptr};
    } else {
        return false;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        return false;
    }
    if (pid == 0) {
        ::execvp(argv[0], const_cast<char *const *>(argv.data()));
        ::_exit(127);
    }
    return true;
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

std::string FormatLocalTime(const char *fmt)
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&now, &local);
    char buf[96]{};
    std::strftime(buf, sizeof(buf), fmt, &local);
    return std::string(buf);
}

std::string FormatTemp(double temp_c)
{
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.1f °C", temp_c);
    return std::string(buf);
}

std::string FormatLoad(double load1, double load5)
{
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.2f / %.2f", load1, load5);
    return std::string(buf);
}

} // namespace prism::shell_plugins
