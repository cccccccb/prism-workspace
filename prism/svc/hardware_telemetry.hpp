#pragma once

#include "prism/protocols/system.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace prism::svc {

// Platform-neutral Prism hardware health bitmask (never raw vendor bits).
namespace HealthFlag {
inline constexpr std::uint32_t kNone = 0U;
inline constexpr std::uint32_t kUnderVoltageNow = 1U << 0U;
inline constexpr std::uint32_t kThermalThrottledNow = 1U << 1U;
inline constexpr std::uint32_t kFreqCappedNow = 1U << 2U;
inline constexpr std::uint32_t kPowerFaultNow = 1U << 3U;

inline constexpr std::uint32_t kUnderVoltageOccurred = 1U << 16U;
inline constexpr std::uint32_t kThermalThrottledOccurred = 1U << 17U;
inline constexpr std::uint32_t kFreqCappedOccurred = 1U << 18U;
inline constexpr std::uint32_t kPowerFaultOccurred = 1U << 19U;
} // namespace HealthFlag

struct BoardIdentity {
    std::string architecture;
    std::string board_model;
    std::vector<std::string> dt_compatibles;
    std::string dmi_vendor;
    std::string dmi_product;
};

struct HwmonSensorRule {
    std::string driver;
    std::vector<std::string> preferred_labels;
};

struct BitmaskBitBinding {
    std::uint8_t bit_index{0U};
    std::uint32_t health_flag{HealthFlag::kNone};
};

struct BitmaskSourceRule {
    std::string name;
    std::vector<std::filesystem::path> paths;
    std::vector<std::filesystem::path> search_roots;
    std::string filename;
    unsigned max_depth{3U};
    int radix{16};
    std::vector<BitmaskBitBinding> bindings;
};

struct MergedHardwareConfig {
    std::vector<HwmonSensorRule> hwmon_cpu_sensors;
    std::vector<std::string> thermal_zone_types;
    std::vector<std::string> excluded_sensor_prefixes;
    std::vector<std::string> hwmon_voltage_alarm_drivers;
    std::vector<BitmaskSourceRule> bitmask_sources;
    double fallback_temp_warn_c{80.0};
    double fallback_temp_crit_c{90.0};
};

BoardIdentity ProbeBoardIdentity();
MergedHardwareConfig LoadHardwareProfiles(const std::vector<std::filesystem::path> &hardware_dirs,
                                          const BoardIdentity &board);

class HardwareTelemetryAggregator final {
public:
    explicit HardwareTelemetryAggregator(std::vector<std::filesystem::path> hardware_dirs = {});

    const std::string &BoardModel() const noexcept
    {
        return board_.board_model;
    }

    proto::system::TelemetryReply Sample();

private:
    struct CachedThermalSensor {
        bool valid{false};
        std::filesystem::path input_path;
        std::string source_name;
        double warn_c{0.0};
        double crit_c{0.0};
    };

    struct CachedBitmaskSource {
        std::string name;
        std::filesystem::path path;
        int radix{16};
        std::vector<BitmaskBitBinding> bindings;
    };

    struct CachedBatteryDevice {
        bool valid{false};
        std::filesystem::path capacity_path;
        std::filesystem::path status_path;
    };

    void DiscoverLocked();
    void DiscoverThermalLocked();
    void DiscoverVoltageAlarmsLocked();
    void DiscoverPowerSuppliesLocked();
    void DiscoverX86ThrottleLocked();
    void DiscoverBitmaskSourcesLocked();
    void RebuildBackendSummaryLocked();

    BoardIdentity board_;
    MergedHardwareConfig config_;

    std::mutex mutex_;
    bool discovered_{false};
    std::chrono::steady_clock::time_point last_discovery_{};

    CachedThermalSensor thermal_;
    CachedBatteryDevice battery_;
    std::vector<std::filesystem::path> voltage_alarm_paths_;
    std::vector<std::filesystem::path> power_supply_health_paths_;
    std::vector<std::filesystem::path> x86_throttle_count_paths_;
    std::vector<CachedBitmaskSource> bitmask_sources_;

    bool x86_throttle_baseline_ready_{false};
    std::uint64_t x86_throttle_last_total_{0ULL};
    std::uint32_t latched_occurred_flags_{HealthFlag::kNone};
    std::string backend_summary_;
};

} // namespace prism::svc
