#include "hardware_telemetry.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>

namespace prism::svc {

namespace {

constexpr const char *kSysHwmonDir = "/sys/class/hwmon";
constexpr const char *kSysThermalDir = "/sys/class/thermal";
constexpr const char *kSysPowerSupplyDir = "/sys/class/power_supply";
constexpr const char *kSysCpuDir = "/sys/devices/system/cpu";
constexpr const char *kProcLoadAvgPath = "/proc/loadavg";
constexpr std::string_view kSysRootPrefix = "/sys/";
constexpr auto kRediscoveryCooldown = std::chrono::seconds(30);

enum class ThermalTripKind : std::uint8_t {
    None,
    Passive,
    Hot,
    Critical,
};

struct TripKindEntry {
    std::string_view text;
    ThermalTripKind kind;
};

constexpr std::array<TripKindEntry, 3> kTripKindTable = {{
    {"passive", ThermalTripKind::Passive},
    {"hot", ThermalTripKind::Hot},
    {"critical", ThermalTripKind::Critical},
}};

constexpr std::array<std::string_view, 6> kPowerSupplyFaultHealths = {{
    "Overheat",
    "Dead",
    "Over voltage",
    "Unspec failure",
    "Watchdog timer expire",
    "Safety timer expire",
}};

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

bool ReadMilliCelsius(const std::filesystem::path &path, double &out_c)
{
    std::ifstream in(path);
    long millideg = 0;
    if (!(in >> millideg)) {
        return false;
    }
    if (millideg <= -50000L || millideg >= 200000L) {
        return false;
    }
    out_c = static_cast<double>(millideg) / 1000.0;
    return true;
}

bool ReadUnsignedCounter(const std::filesystem::path &path, std::uint64_t &out_val)
{
    std::ifstream in(path);
    std::uint64_t value = 0ULL;
    if (!(in >> value)) {
        return false;
    }
    out_val = value;
    return true;
}

bool ReadBitmaskToken(const std::filesystem::path &path, int radix, std::uint32_t &out_mask)
{
    std::ifstream in(path);
    std::string token;
    if (!(in >> token)) {
        return false;
    }
    try {
        out_mask = static_cast<std::uint32_t>(std::stoul(token, nullptr, radix));
        return true;
    } catch (...) {
        return false;
    }
}

void ReadLoadAvg(double &load_1m, double &load_5m)
{
    std::ifstream in(kProcLoadAvgPath);
    in >> load_1m >> load_5m;
}

ThermalTripKind ParseTripKind(std::string_view text) noexcept
{
    for (const auto &entry : kTripKindTable) {
        if (entry.text == text) {
            return entry.kind;
        }
    }
    return ThermalTripKind::None;
}

bool IsPowerSupplyFaultHealth(std::string_view health) noexcept
{
    for (const std::string_view fault : kPowerSupplyFaultHealths) {
        if (health == fault) {
            return true;
        }
    }
    return false;
}

bool IsExcludedSensor(std::string_view name, const std::vector<std::string> &excluded) noexcept
{
    for (const auto &prefix : excluded) {
        if (!prefix.empty() && name.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

bool IsCanonicalUnderSysfs(const std::filesystem::path &path)
{
    std::error_code ec;
    const auto canon = std::filesystem::canonical(path, ec);
    if (ec) {
        return false;
    }
    const std::string text = canon.string();
    return text.starts_with(kSysRootPrefix);
}

void NormalizeThermalThresholds(double hw_warn_c, double hw_crit_c,
                                const MergedHardwareConfig &config, double &out_warn_c,
                                double &out_crit_c) noexcept
{
    const bool crit_valid = hw_crit_c >= 45.0 && hw_crit_c <= 130.0;
    const bool warn_valid = hw_warn_c >= 35.0 && hw_warn_c <= 125.0;

    if (crit_valid) {
        out_crit_c = hw_crit_c;
        if (warn_valid && hw_warn_c <= hw_crit_c - 2.0) {
            out_warn_c = hw_warn_c;
        } else {
            out_warn_c = std::max(40.0, hw_crit_c - 10.0);
        }
        return;
    }

    if (warn_valid) {
        out_warn_c = hw_warn_c;
        out_crit_c = hw_warn_c + 10.0;
        return;
    }

    out_warn_c = config.fallback_temp_warn_c;
    out_crit_c = config.fallback_temp_crit_c;
}

std::filesystem::path SearchBoundedSysfsFile(const std::filesystem::path &root,
                                             std::string_view filename, unsigned max_depth)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec) || ec) {
        return {};
    }

    std::filesystem::recursive_directory_iterator it(
        root, std::filesystem::directory_options::skip_permission_denied, ec);
    std::filesystem::recursive_directory_iterator end;
    while (!ec && it != end) {
        if (static_cast<unsigned>(it.depth()) > max_depth) {
            it.disable_recursion_pending();
            it.increment(ec);
            continue;
        }
        if (it->path().filename() == filename && it->is_regular_file(ec) && !ec) {
            if (IsCanonicalUnderSysfs(it->path())) {
                return it->path();
            }
        }
        if (static_cast<unsigned>(it.depth()) >= max_depth) {
            it.disable_recursion_pending();
        }
        it.increment(ec);
    }
    return {};
}

} // namespace

HardwareTelemetryAggregator::HardwareTelemetryAggregator(
    std::vector<std::filesystem::path> hardware_dirs)
    : board_(ProbeBoardIdentity()), config_(LoadHardwareProfiles(hardware_dirs, board_))
{
}

void HardwareTelemetryAggregator::DiscoverThermalLocked()
{
    thermal_ = {};

    // Priority tier: lower score is preferred.
    // 0..999: configured hwmon CPU sensors (driver order * 16 + label order)
    // 1000..1999: configured thermal_zone types (excluding generic acpitz fallback)
    // 2000+: generic acpitz / fallback thermal_zone
    std::size_t best_score = std::numeric_limits<std::size_t>::max();
    CachedThermalSensor best;

    std::error_code ec;
    for (const auto &hwmon_entry : std::filesystem::directory_iterator(kSysHwmonDir, ec)) {
        if (ec) {
            break;
        }
        const std::string drv = ReadTrimmedLine(hwmon_entry.path() / "name");
        if (drv.empty() || IsExcludedSensor(drv, config_.excluded_sensor_prefixes)) {
            continue;
        }

        std::size_t drv_idx = config_.hwmon_cpu_sensors.size();
        for (std::size_t i = 0U; i < config_.hwmon_cpu_sensors.size(); ++i) {
            if (config_.hwmon_cpu_sensors[i].driver == drv) {
                drv_idx = i;
                break;
            }
        }
        if (drv_idx >= config_.hwmon_cpu_sensors.size()) {
            continue;
        }

        const auto &rule = config_.hwmon_cpu_sensors[drv_idx];
        for (int ch = 1; ch <= 16; ++ch) {
            const std::string prefix = "temp" + std::to_string(ch);
            const auto input_path = hwmon_entry.path() / (prefix + "_input");
            double probe_temp = 0.0;
            if (!ReadMilliCelsius(input_path, probe_temp)) {
                continue;
            }

            const std::string label = ReadTrimmedLine(hwmon_entry.path() / (prefix + "_label"));
            std::size_t label_rank = rule.preferred_labels.size();
            for (std::size_t j = 0U; j < rule.preferred_labels.size(); ++j) {
                if (rule.preferred_labels[j] == label) {
                    label_rank = j;
                    break;
                }
            }

            const std::size_t score = drv_idx * 16U + label_rank;
            if (score < best_score) {
                double hw_max = 0.0;
                double hw_crit = 0.0;
                (void)ReadMilliCelsius(hwmon_entry.path() / (prefix + "_max"), hw_max);
                (void)ReadMilliCelsius(hwmon_entry.path() / (prefix + "_crit"), hw_crit);

                CachedThermalSensor cand;
                cand.valid = true;
                cand.input_path = input_path;
                cand.source_name = "hwmon:" + drv + (label.empty() ? "" : ("/" + label));
                NormalizeThermalThresholds(hw_max, hw_crit, config_, cand.warn_c, cand.crit_c);

                best = std::move(cand);
                best_score = score;
            }
        }
    }

    ec.clear();
    for (const auto &tz_entry : std::filesystem::directory_iterator(kSysThermalDir, ec)) {
        if (ec) {
            break;
        }
        const std::string dir_name = tz_entry.path().filename().string();
        if (!dir_name.starts_with("thermal_zone")) {
            continue;
        }
        const std::string tz_type = ReadTrimmedLine(tz_entry.path() / "type");
        if (tz_type.empty() || IsExcludedSensor(tz_type, config_.excluded_sensor_prefixes)) {
            continue;
        }

        const auto temp_path = tz_entry.path() / "temp";
        double probe_temp = 0.0;
        if (!ReadMilliCelsius(temp_path, probe_temp)) {
            continue;
        }

        std::size_t type_idx = config_.thermal_zone_types.size();
        for (std::size_t i = 0U; i < config_.thermal_zone_types.size(); ++i) {
            if (config_.thermal_zone_types[i] == tz_type) {
                type_idx = i;
                break;
            }
        }
        if (type_idx >= config_.thermal_zone_types.size()) {
            continue;
        }

        const bool is_last_fallback = (type_idx + 1U == config_.thermal_zone_types.size());
        const std::size_t score = (is_last_fallback ? 2000U : 1000U) + type_idx;
        if (score >= best_score) {
            continue;
        }

        double trip_warn = 0.0;
        double trip_crit = 0.0;
        for (int trip = 0; trip < 8; ++trip) {
            const std::string tp = "trip_point_" + std::to_string(trip);
            const ThermalTripKind kind =
                ParseTripKind(ReadTrimmedLine(tz_entry.path() / (tp + "_type")));
            if (kind == ThermalTripKind::None) {
                continue;
            }
            double trip_temp = 0.0;
            if (!ReadMilliCelsius(tz_entry.path() / (tp + "_temp"), trip_temp)) {
                continue;
            }
            if (kind == ThermalTripKind::Critical) {
                if (trip_crit <= 0.0 || trip_temp < trip_crit) {
                    trip_crit = trip_temp;
                }
            } else if (kind == ThermalTripKind::Hot || kind == ThermalTripKind::Passive) {
                if (trip_warn <= 0.0 || trip_temp < trip_warn) {
                    trip_warn = trip_temp;
                }
            }
        }

        CachedThermalSensor cand;
        cand.valid = true;
        cand.input_path = temp_path;
        cand.source_name = "thermal:" + tz_type;
        NormalizeThermalThresholds(trip_warn, trip_crit, config_, cand.warn_c, cand.crit_c);

        best = std::move(cand);
        best_score = score;
    }

    if (best.valid) {
        thermal_ = std::move(best);
    }
}

void HardwareTelemetryAggregator::DiscoverVoltageAlarmsLocked()
{
    voltage_alarm_paths_.clear();
    std::error_code ec;
    for (const auto &hwmon_entry : std::filesystem::directory_iterator(kSysHwmonDir, ec)) {
        if (ec) {
            break;
        }
        const std::string drv = ReadTrimmedLine(hwmon_entry.path() / "name");
        const bool is_preferred_drv = std::find(config_.hwmon_voltage_alarm_drivers.begin(),
                                                config_.hwmon_voltage_alarm_drivers.end(),
                                                drv) != config_.hwmon_voltage_alarm_drivers.end();

        std::error_code file_ec;
        for (const auto &file_entry :
             std::filesystem::directory_iterator(hwmon_entry.path(), file_ec)) {
            if (file_ec) {
                break;
            }
            const std::string fname = file_entry.path().filename().string();
            const bool is_volt_alarm =
                fname.starts_with("in") && (fname.ends_with("_lcrit_alarm") ||
                                            (is_preferred_drv && fname.ends_with("_min_alarm")));
            if (is_volt_alarm) {
                voltage_alarm_paths_.push_back(file_entry.path());
            }
        }
    }
}

void HardwareTelemetryAggregator::DiscoverPowerSuppliesLocked()
{
    battery_ = {};
    power_supply_health_paths_.clear();
    std::error_code ec;
    for (const auto &ps_entry : std::filesystem::directory_iterator(kSysPowerSupplyDir, ec)) {
        if (ec) {
            break;
        }
        const auto health_path = ps_entry.path() / "health";
        std::error_code exists_ec;
        if (std::filesystem::is_regular_file(health_path, exists_ec) && !exists_ec) {
            power_supply_health_paths_.push_back(health_path);
        }
        if (!battery_.valid && ReadTrimmedLine(ps_entry.path() / "type") == "Battery") {
            battery_.valid = true;
            battery_.capacity_path = ps_entry.path() / "capacity";
            battery_.status_path = ps_entry.path() / "status";
        }
    }
}

void HardwareTelemetryAggregator::DiscoverX86ThrottleLocked()
{
    x86_throttle_count_paths_.clear();
    std::error_code ec;
    for (const auto &cpu_entry : std::filesystem::directory_iterator(kSysCpuDir, ec)) {
        if (ec) {
            break;
        }
        const std::string name = cpu_entry.path().filename().string();
        if (name.size() <= 3U || !name.starts_with("cpu") ||
            !std::isdigit(static_cast<unsigned char>(name[3]))) {
            continue;
        }
        const auto dir = cpu_entry.path() / "thermal_throttle";
        std::error_code sub_ec;
        if (!std::filesystem::is_directory(dir, sub_ec) || sub_ec) {
            continue;
        }
        for (const char *counter_name : {"package_throttle_count", "core_throttle_count"}) {
            const auto path = dir / counter_name;
            std::uint64_t probe = 0ULL;
            if (ReadUnsignedCounter(path, probe)) {
                x86_throttle_count_paths_.push_back(path);
            }
        }
    }
}

void HardwareTelemetryAggregator::DiscoverBitmaskSourcesLocked()
{
    bitmask_sources_.clear();
    for (const auto &rule : config_.bitmask_sources) {
        std::filesystem::path resolved;
        for (const auto &candidate : rule.paths) {
            std::uint32_t probe = 0U;
            if (IsCanonicalUnderSysfs(candidate) &&
                ReadBitmaskToken(candidate, rule.radix, probe)) {
                resolved = candidate;
                break;
            }
        }

        if (resolved.empty() && !rule.filename.empty()) {
            for (const auto &root : rule.search_roots) {
                const auto found = SearchBoundedSysfsFile(root, rule.filename, rule.max_depth);
                std::uint32_t probe = 0U;
                if (!found.empty() && ReadBitmaskToken(found, rule.radix, probe)) {
                    resolved = found;
                    break;
                }
            }
        }

        if (!resolved.empty()) {
            bitmask_sources_.push_back({rule.name, resolved, rule.radix, rule.bindings});
        }
    }
}

void HardwareTelemetryAggregator::RebuildBackendSummaryLocked()
{
    std::vector<std::string> parts;
    parts.emplace_back("linux-sysfs");
    if (!voltage_alarm_paths_.empty()) {
        parts.emplace_back("hwmon-volt");
    }
    if (!power_supply_health_paths_.empty() || battery_.valid) {
        parts.emplace_back("power-supply");
    }
    if (!x86_throttle_count_paths_.empty()) {
        parts.emplace_back("x86-throttle");
    }
    for (const auto &src : bitmask_sources_) {
        parts.push_back(src.name);
    }

    backend_summary_.clear();
    for (std::size_t i = 0U; i < parts.size(); ++i) {
        if (i > 0U) {
            backend_summary_ += '+';
        }
        backend_summary_ += parts[i];
    }
}

void HardwareTelemetryAggregator::DiscoverLocked()
{
    DiscoverThermalLocked();
    DiscoverVoltageAlarmsLocked();
    DiscoverPowerSuppliesLocked();
    DiscoverX86ThrottleLocked();
    DiscoverBitmaskSourcesLocked();
    RebuildBackendSummaryLocked();
    discovered_ = true;
    last_discovery_ = std::chrono::steady_clock::now();
}

proto::system::TelemetryReply HardwareTelemetryAggregator::Sample()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!discovered_) {
        DiscoverLocked();
    }

    proto::system::TelemetryReply reply;
    bool need_rediscover = false;

    if (thermal_.valid) {
        if (ReadMilliCelsius(thermal_.input_path, reply.cpu_temp_c)) {
            reply.temp_available = true;
            reply.temp_warn_c = thermal_.warn_c;
            reply.temp_crit_c = thermal_.crit_c;
            reply.temp_source = thermal_.source_name;
        } else {
            need_rediscover = true;
        }
    }

    std::uint32_t live_flags = HealthFlag::kNone;
    std::uint32_t occurred_flags = latched_occurred_flags_;

    for (const auto &alarm_path : voltage_alarm_paths_) {
        std::uint64_t alarm = 0ULL;
        if (ReadUnsignedCounter(alarm_path, alarm)) {
            if (alarm != 0ULL) {
                live_flags |= HealthFlag::kUnderVoltageNow;
                occurred_flags |= HealthFlag::kUnderVoltageOccurred;
            }
        } else {
            need_rediscover = true;
        }
    }

    for (const auto &ps_path : power_supply_health_paths_) {
        const std::string health = ReadTrimmedLine(ps_path);
        if (health.empty()) {
            need_rediscover = true;
            continue;
        }
        if (IsPowerSupplyFaultHealth(health)) {
            live_flags |= HealthFlag::kPowerFaultNow;
            occurred_flags |= HealthFlag::kPowerFaultOccurred;
        }
    }

    if (!x86_throttle_count_paths_.empty()) {
        std::uint64_t total_events = 0ULL;
        bool any_ok = false;
        for (const auto &cnt_path : x86_throttle_count_paths_) {
            std::uint64_t count = 0ULL;
            if (ReadUnsignedCounter(cnt_path, count)) {
                total_events += count;
                any_ok = true;
            }
        }
        if (any_ok) {
            if (x86_throttle_baseline_ready_ && total_events > x86_throttle_last_total_) {
                live_flags |= HealthFlag::kThermalThrottledNow;
            }
            if (total_events > 0ULL) {
                occurred_flags |= HealthFlag::kThermalThrottledOccurred;
            }
            x86_throttle_last_total_ = total_events;
            x86_throttle_baseline_ready_ = true;
        } else {
            need_rediscover = true;
        }
    }

    for (const auto &src : bitmask_sources_) {
        std::uint32_t raw_mask = 0U;
        if (!ReadBitmaskToken(src.path, src.radix, raw_mask)) {
            need_rediscover = true;
            continue;
        }
        for (const auto &binding : src.bindings) {
            if ((raw_mask & (1U << binding.bit_index)) != 0U) {
                if (binding.health_flag < HealthFlag::kUnderVoltageOccurred) {
                    live_flags |= binding.health_flag;
                    occurred_flags |= (binding.health_flag << 16U);
                } else {
                    occurred_flags |= binding.health_flag;
                }
            }
        }
    }

    latched_occurred_flags_ |= occurred_flags;
    const std::uint32_t combined_flags = live_flags | latched_occurred_flags_;

    reply.health_flags = combined_flags;
    reply.under_voltage_now = (combined_flags & HealthFlag::kUnderVoltageNow) != 0U;
    reply.under_voltage_occurred = (combined_flags & HealthFlag::kUnderVoltageOccurred) != 0U;
    reply.thermal_throttled_now = (combined_flags & HealthFlag::kThermalThrottledNow) != 0U;
    reply.thermal_throttled_occurred =
        (combined_flags & HealthFlag::kThermalThrottledOccurred) != 0U;

    if (battery_.valid) {
        reply.battery_present = true;
        std::uint64_t pct = 100ULL;
        if (ReadUnsignedCounter(battery_.capacity_path, pct)) {
            reply.battery_percent =
                static_cast<std::uint32_t>(std::min<std::uint64_t>(pct, 100ULL));
        } else {
            need_rediscover = true;
        }
        const std::string status = ReadTrimmedLine(battery_.status_path);
        reply.battery_charging = (status == "Charging" || status == "Full");
        reply.battery_status = status.empty() ? "Battery" : status;
    }

    const bool has_power_monitor = !voltage_alarm_paths_.empty() ||
                                   !power_supply_health_paths_.empty() || battery_.valid ||
                                   !bitmask_sources_.empty();
    const bool power_fault_now = (combined_flags & HealthFlag::kPowerFaultNow) != 0U;
    const bool power_fault_occ = (combined_flags & HealthFlag::kPowerFaultOccurred) != 0U;
    if (reply.under_voltage_now || power_fault_now) {
        reply.power_health = proto::system::HealthSeverity::Critical;
    } else if (reply.under_voltage_occurred || power_fault_occ) {
        reply.power_health = proto::system::HealthSeverity::Warning;
    } else if (has_power_monitor) {
        reply.power_health = proto::system::HealthSeverity::Nominal;
    } else {
        reply.power_health = proto::system::HealthSeverity::Unknown;
    }

    const bool temp_crit =
        reply.temp_available && reply.temp_crit_c > 0.0 && reply.cpu_temp_c >= reply.temp_crit_c;
    const bool temp_warn =
        reply.temp_available && reply.temp_warn_c > 0.0 && reply.cpu_temp_c >= reply.temp_warn_c;
    const bool has_thermal_monitor =
        reply.temp_available || !x86_throttle_count_paths_.empty() || !bitmask_sources_.empty();
    if (reply.thermal_throttled_now || temp_crit) {
        reply.thermal_health = proto::system::HealthSeverity::Critical;
    } else if (reply.thermal_throttled_occurred || temp_warn) {
        reply.thermal_health = proto::system::HealthSeverity::Warning;
    } else if (has_thermal_monitor) {
        reply.thermal_health = proto::system::HealthSeverity::Nominal;
    } else {
        reply.thermal_health = proto::system::HealthSeverity::Unknown;
    }

    reply.telemetry_backend = backend_summary_;
    ReadLoadAvg(reply.load_avg_1m, reply.load_avg_5m);

    if (need_rediscover &&
        std::chrono::steady_clock::now() - last_discovery_ >= kRediscoveryCooldown) {
        DiscoverLocked();
    }

    return reply;
}

} // namespace prism::svc
