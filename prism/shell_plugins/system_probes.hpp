#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace prism::shell_plugins {

struct NetworkStatus {
    bool online{false};
    bool wireless{false};
    std::string interface_name;
    std::string ipv4_address;
    int link_speed_mbps{0};
};

struct PowerStatus {
    bool has_battery{false};
    bool charging{false};
    int capacity_pct{100};
    std::string status_text{"AC Power"};
};

struct BluetoothStatus {
    bool available{false};
    bool powered{false};
    std::string adapter_name;
};

struct BrightnessStatus {
    bool available{false};
    int percent{85};
    std::string device_name;
};

NetworkStatus ProbeNetwork();
PowerStatus ProbePower();
BluetoothStatus ProbeBluetooth();
BrightnessStatus ProbeBrightness();
bool SetBrightnessPct(int percent);
bool RunSessionPowerAction(std::string_view action);
std::string FormatUptime(std::uint64_t uptime_sec);
std::string FormatMemoryUsage(std::uint64_t available_kb, std::uint64_t total_kb);
std::string FormatLocalTime(const char *fmt);
std::string FormatTemp(double temp_c);
std::string FormatLoad(double load1, double load5);

} // namespace prism::shell_plugins
