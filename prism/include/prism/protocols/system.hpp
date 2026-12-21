#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace prism::proto::system {

inline constexpr std::string_view kServiceName = "prism.system";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    GetInfo = 1,
    GetTelemetry = 2,
    GetClock = 3,
};

struct InfoReply {
    std::string hostname;
    std::string kernel_release;
    std::string architecture;
    std::uint32_t cpu_cores{0};
    std::uint64_t memory_total_kb{0};
    std::uint64_t memory_available_kb{0};
    std::uint64_t uptime_sec{0};
};

struct GetInfo {
    static constexpr std::string_view kServiceName = system::kServiceName;
    static constexpr svc::ServiceId kServiceId = system::kServiceId;
    static constexpr std::string_view kMethodName = "system.get_info";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GetInfo);
    using Reply = InfoReply;
};

struct TelemetryReply {
    double cpu_temp_c{0.0};
    bool temp_available{false};
    std::uint32_t throttled_flags{0};
    bool under_voltage_now{false};
    bool under_voltage_occurred{false};
    double load_avg_1m{0.0};
    double load_avg_5m{0.0};
};

struct GetTelemetry {
    static constexpr std::string_view kServiceName = system::kServiceName;
    static constexpr svc::ServiceId kServiceId = system::kServiceId;
    static constexpr std::string_view kMethodName = "system.get_telemetry";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GetTelemetry);
    using Reply = TelemetryReply;
};

struct ClockReply {
    std::uint64_t wall_epoch_ms{0};
    std::uint64_t monotonic_ms{0};
};

struct GetClock {
    static constexpr std::string_view kServiceName = system::kServiceName;
    static constexpr svc::ServiceId kServiceId = system::kServiceId;
    static constexpr std::string_view kMethodName = "system.get_clock";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GetClock);
    using Reply = ClockReply;
};

inline void to_json(nlohmann::json &j, const GetInfo &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, GetInfo &)
{
}

inline void to_json(nlohmann::json &j, const GetTelemetry &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, GetTelemetry &)
{
}

inline void to_json(nlohmann::json &j, const GetClock &)
{
    j = nlohmann::json::object();
}

inline void from_json(const nlohmann::json &, GetClock &)
{
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(InfoReply, hostname, kernel_release, architecture,
                                                cpu_cores, memory_total_kb, memory_available_kb,
                                                uptime_sec)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TelemetryReply, cpu_temp_c, temp_available,
                                                throttled_flags, under_voltage_now,
                                                under_voltage_occurred, load_avg_1m, load_avg_5m)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ClockReply, wall_epoch_ms, monotonic_ms)

} // namespace prism::proto::system
