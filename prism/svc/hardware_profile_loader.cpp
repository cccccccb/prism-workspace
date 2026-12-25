#include "hardware_telemetry.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <string_view>
#include <sys/utsname.h>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxProfileBytes = 64U * 1024U;
constexpr std::size_t kMaxProfileFiles = 64U;
constexpr std::string_view kSysfsRootPrefix = "/sys/";

struct HwmonSensorRuleDto {
    std::string driver;
    std::vector<std::string> preferred_labels;
};

struct ProfileMatchDto {
    std::vector<std::string> dt_compatible_prefixes;
    std::vector<std::string> dmi_product_prefixes;
    std::vector<std::string> dmi_vendor_prefixes;
    std::vector<std::string> architectures;
};

struct BitmaskSourceDto {
    std::string name;
    std::vector<std::string> paths;
    std::vector<std::string> search_roots;
    std::string filename;
    unsigned max_depth{3U};
    int radix{16};
    std::map<std::string, unsigned> bits;
};

struct HardwareProfileFileDto {
    std::string profile_id;
    ProfileMatchDto match;
    std::vector<HwmonSensorRuleDto> hwmon_cpu_sensors;
    std::vector<std::string> thermal_zone_types;
    std::vector<std::string> excluded_sensor_prefixes;
    std::vector<std::string> hwmon_voltage_alarm_drivers;
    std::vector<BitmaskSourceDto> bitmask_sources;
    double fallback_temp_warn_c{0.0};
    double fallback_temp_crit_c{0.0};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HwmonSensorRuleDto, driver, preferred_labels)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ProfileMatchDto, dt_compatible_prefixes,
                                                dmi_product_prefixes, dmi_vendor_prefixes,
                                                architectures)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BitmaskSourceDto, name, paths, search_roots,
                                                filename, max_depth, radix, bits)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HardwareProfileFileDto, profile_id, match,
                                                hwmon_cpu_sensors, thermal_zone_types,
                                                excluded_sensor_prefixes,
                                                hwmon_voltage_alarm_drivers, bitmask_sources,
                                                fallback_temp_warn_c, fallback_temp_crit_c)

struct BitSemanticEntry {
    std::string_view key;
    std::uint32_t flag;
};

constexpr std::array<BitSemanticEntry, 8> kBitSemantics = {{
    {"under_voltage_now", HealthFlag::kUnderVoltageNow},
    {"thermal_throttled_now", HealthFlag::kThermalThrottledNow},
    {"freq_capped_now", HealthFlag::kFreqCappedNow},
    {"power_fault_now", HealthFlag::kPowerFaultNow},
    {"under_voltage_occurred", HealthFlag::kUnderVoltageOccurred},
    {"thermal_throttled_occurred", HealthFlag::kThermalThrottledOccurred},
    {"freq_capped_occurred", HealthFlag::kFreqCappedOccurred},
    {"power_fault_occurred", HealthFlag::kPowerFaultOccurred},
}};

constexpr std::array<std::string_view, 9> kGenericDmiPlaceholders = {{
    "to be filled by o.e.m.",
    "default string",
    "default",
    "system product name",
    "system manufacturer",
    "not specified",
    "unknown",
    "none",
    "n/a",
}};

std::string TrimAscii(std::string value)
{
    while (!value.empty() && (value.back() == '\0' || value.back() == '\r' ||
                              value.back() == '\n' || value.back() == ' ')) {
        value.pop_back();
    }
    std::size_t start = 0U;
    while (start < value.size() && value[start] == ' ') {
        ++start;
    }
    if (start > 0U) {
        value.erase(0U, start);
    }
    return value;
}

std::string ReadTrimmedFile(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::string line;
    if (!std::getline(in, line)) {
        return {};
    }
    return TrimAscii(std::move(line));
}

bool IsGenericDmiPlaceholder(std::string_view text)
{
    if (text.empty()) {
        return true;
    }
    std::string lower;
    lower.reserve(text.size());
    for (const char ch : text) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    for (const std::string_view placeholder : kGenericDmiPlaceholders) {
        if (lower == placeholder) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> ReadNullSeparatedTokens(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::string raw(4096U, '\0');
    in.read(raw.data(), static_cast<std::streamsize>(raw.size()));
    raw.resize(static_cast<std::size_t>(in.gcount()));

    std::vector<std::string> tokens;
    std::size_t pos = 0U;
    while (pos < raw.size()) {
        const std::size_t end = raw.find('\0', pos);
        const std::size_t len = (end == std::string::npos) ? (raw.size() - pos) : (end - pos);
        if (len > 0U) {
            tokens.emplace_back(raw.substr(pos, len));
        }
        if (end == std::string::npos) {
            break;
        }
        pos = end + 1U;
    }
    return tokens;
}

bool HasParentTraversal(const std::filesystem::path &path) noexcept
{
    for (const auto &part : path) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

bool IsSafeSysfsPath(const std::string &raw) noexcept
{
    if (raw.size() <= kSysfsRootPrefix.size() || !raw.starts_with(kSysfsRootPrefix)) {
        return false;
    }
    const std::filesystem::path path(raw);
    return path.is_absolute() && !HasParentTraversal(path);
}

bool IsSafeSingleFilename(std::string_view name) noexcept
{
    if (name.empty() || name.size() > 128U || name == "." || name == "..") {
        return false;
    }
    return name.find('/') == std::string_view::npos && name.find('\0') == std::string_view::npos;
}

std::uint32_t ResolveBitSemantic(std::string_view key) noexcept
{
    for (const auto &entry : kBitSemantics) {
        if (entry.key == key) {
            return entry.flag;
        }
    }
    return HealthFlag::kNone;
}

bool MatchesAnyPrefix(const std::vector<std::string> &prefixes, std::string_view value) noexcept
{
    for (const auto &prefix : prefixes) {
        if (!prefix.empty() && value.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

bool MatchesBoard(const ProfileMatchDto &match, const BoardIdentity &board) noexcept
{
    if (!match.architectures.empty()) {
        const bool arch_ok = std::find(match.architectures.begin(), match.architectures.end(),
                                       board.architecture) != match.architectures.end();
        if (!arch_ok) {
            return false;
        }
    }
    if (!match.dt_compatible_prefixes.empty()) {
        bool dt_ok = false;
        for (const auto &compat : board.dt_compatibles) {
            if (MatchesAnyPrefix(match.dt_compatible_prefixes, compat)) {
                dt_ok = true;
                break;
            }
        }
        if (!dt_ok) {
            return false;
        }
    }
    if (!match.dmi_product_prefixes.empty() &&
        !MatchesAnyPrefix(match.dmi_product_prefixes, board.dmi_product)) {
        return false;
    }
    if (!match.dmi_vendor_prefixes.empty() &&
        !MatchesAnyPrefix(match.dmi_vendor_prefixes, board.dmi_vendor)) {
        return false;
    }
    return true;
}

MergedHardwareConfig BuildBuiltinFallbackConfig()
{
    MergedHardwareConfig out;
    out.hwmon_cpu_sensors = {
        {"coretemp", {"Package id 0", "Core 0"}},
        {"k10temp", {"Tdie", "Tctl"}},
        {"zenpower", {"Tdie", "Tctl"}},
        {"cpu_thermal", {}},
        {"soc_thermal", {}},
    };
    out.thermal_zone_types = {"x86_pkg_temp", "cpu-thermal", "soc-thermal",
                              "CPU-therm",    "TCPU",        "acpitz"};
    out.excluded_sensor_prefixes = {"iwlwifi", "r8169", "nvme", "bat", "pch_"};
    out.hwmon_voltage_alarm_drivers = {"rpi_volt"};
    out.fallback_temp_warn_c = 80.0;
    out.fallback_temp_crit_c = 90.0;
    return out;
}

void MergeProfileDto(const HardwareProfileFileDto &dto, MergedHardwareConfig &out)
{
    for (const auto &rule : dto.hwmon_cpu_sensors) {
        if (!rule.driver.empty()) {
            out.hwmon_cpu_sensors.push_back({rule.driver, rule.preferred_labels});
        }
    }
    for (const auto &tz : dto.thermal_zone_types) {
        if (!tz.empty()) {
            out.thermal_zone_types.push_back(tz);
        }
    }
    for (const auto &prefix : dto.excluded_sensor_prefixes) {
        if (!prefix.empty()) {
            out.excluded_sensor_prefixes.push_back(prefix);
        }
    }
    for (const auto &drv : dto.hwmon_voltage_alarm_drivers) {
        if (!drv.empty()) {
            out.hwmon_voltage_alarm_drivers.push_back(drv);
        }
    }

    for (const auto &src : dto.bitmask_sources) {
        BitmaskSourceRule rule;
        rule.name = src.name.empty() ? dto.profile_id : src.name;
        rule.max_depth = std::min(src.max_depth, 4U);
        rule.radix = (src.radix == 10 || src.radix == 16) ? src.radix : 16;
        for (const auto &raw_path : src.paths) {
            if (IsSafeSysfsPath(raw_path)) {
                rule.paths.emplace_back(raw_path);
            }
        }
        if (IsSafeSingleFilename(src.filename)) {
            rule.filename = src.filename;
            for (const auto &raw_root : src.search_roots) {
                if (IsSafeSysfsPath(raw_root)) {
                    rule.search_roots.emplace_back(raw_root);
                }
            }
        }
        for (const auto &[semantic_key, bit_idx] : src.bits) {
            const std::uint32_t flag = ResolveBitSemantic(semantic_key);
            if (flag != HealthFlag::kNone && bit_idx < 32U) {
                rule.bindings.push_back({static_cast<std::uint8_t>(bit_idx), flag});
            }
        }
        if (!rule.bindings.empty() && (!rule.paths.empty() || !rule.search_roots.empty())) {
            out.bitmask_sources.push_back(std::move(rule));
        }
    }

    if (dto.fallback_temp_warn_c > 30.0 && dto.fallback_temp_warn_c < 130.0) {
        out.fallback_temp_warn_c = dto.fallback_temp_warn_c;
    }
    if (dto.fallback_temp_crit_c > 40.0 && dto.fallback_temp_crit_c < 140.0) {
        out.fallback_temp_crit_c = dto.fallback_temp_crit_c;
    }
}

} // namespace

BoardIdentity ProbeBoardIdentity()
{
    BoardIdentity board;
    utsname uts{};
    if (::uname(&uts) == 0) {
        board.architecture = uts.machine;
    }

    board.dt_compatibles = ReadNullSeparatedTokens("/sys/firmware/devicetree/base/compatible");
    const std::string dt_model = ReadTrimmedFile("/sys/firmware/devicetree/base/model");
    if (!dt_model.empty()) {
        board.board_model = dt_model;
    }

    const std::string vendor = ReadTrimmedFile("/sys/class/dmi/id/sys_vendor");
    const std::string product = ReadTrimmedFile("/sys/class/dmi/id/product_name");
    const std::string board_name = ReadTrimmedFile("/sys/class/dmi/id/board_name");
    if (!IsGenericDmiPlaceholder(vendor)) {
        board.dmi_vendor = vendor;
    }
    if (!IsGenericDmiPlaceholder(product)) {
        board.dmi_product = product;
    } else if (!IsGenericDmiPlaceholder(board_name)) {
        board.dmi_product = board_name;
    }

    if (board.board_model.empty()) {
        if (!board.dmi_vendor.empty() && !board.dmi_product.empty() &&
            board.dmi_vendor != board.dmi_product) {
            board.board_model = board.dmi_vendor + " " + board.dmi_product;
        } else if (!board.dmi_product.empty()) {
            board.board_model = board.dmi_product;
        } else if (!board.dmi_vendor.empty()) {
            board.board_model = board.dmi_vendor;
        }
    }

    return board;
}

MergedHardwareConfig LoadHardwareProfiles(const std::vector<std::filesystem::path> &hardware_dirs,
                                          const BoardIdentity &board)
{
    MergedHardwareConfig merged;
    std::size_t loaded_files = 0U;

    for (const auto &dir : hardware_dirs) {
        std::error_code ec;
        if (dir.empty() || !std::filesystem::is_directory(dir, ec) || ec) {
            continue;
        }

        std::vector<std::filesystem::path> files;
        for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) {
                break;
            }
            if (entry.is_regular_file(ec) && entry.path().extension() == ".json") {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());

        for (const auto &file : files) {
            if (loaded_files >= kMaxProfileFiles) {
                break;
            }
            std::ifstream in(file, std::ios::binary);
            if (!in) {
                continue;
            }
            std::string raw(kMaxProfileBytes + 1U, '\0');
            in.read(raw.data(), static_cast<std::streamsize>(raw.size()));
            if (in.bad() || static_cast<std::size_t>(in.gcount()) > kMaxProfileBytes) {
                continue;
            }
            raw.resize(static_cast<std::size_t>(in.gcount()));

            try {
                const auto parsed = nlohmann::json::parse(raw);
                const auto dto = parsed.get<HardwareProfileFileDto>();
                ++loaded_files;
                if (MatchesBoard(dto.match, board)) {
                    MergeProfileDto(dto, merged);
                }
            } catch (const std::exception &err) {
                std::cerr << "prismd: skipping invalid hardware profile '" << file.string()
                          << "': " << err.what() << "\n";
            }
        }
    }

    if (loaded_files == 0U ||
        (merged.hwmon_cpu_sensors.empty() && merged.thermal_zone_types.empty())) {
        const auto fallback = BuildBuiltinFallbackConfig();
        if (merged.hwmon_cpu_sensors.empty()) {
            merged.hwmon_cpu_sensors = fallback.hwmon_cpu_sensors;
        }
        if (merged.thermal_zone_types.empty()) {
            merged.thermal_zone_types = fallback.thermal_zone_types;
        }
        if (merged.excluded_sensor_prefixes.empty()) {
            merged.excluded_sensor_prefixes = fallback.excluded_sensor_prefixes;
        }
        if (merged.hwmon_voltage_alarm_drivers.empty()) {
            merged.hwmon_voltage_alarm_drivers = fallback.hwmon_voltage_alarm_drivers;
        }
    }

    if (merged.fallback_temp_warn_c <= 0.0) {
        merged.fallback_temp_warn_c = 80.0;
    }
    if (merged.fallback_temp_crit_c <= merged.fallback_temp_warn_c) {
        merged.fallback_temp_crit_c = merged.fallback_temp_warn_c + 10.0;
    }

    return merged;
}

} // namespace prism::svc
