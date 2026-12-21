#include "prism/protocols/system.hpp"
#include "prism/svc/service_module.hpp"

#include <array>
#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/utsname.h>
#include <thread>
#include <unistd.h>
#include <utility>

namespace prism::svc {

namespace {

#define PRISM_SYS_THERMAL_ZONE0 "/sys/class/thermal/thermal_zone0/temp"
#define PRISM_SYS_RPI_THROTTLED "/sys/devices/platform/soc/soc:firmware/get_throttled"
#define PRISM_PROC_MEMINFO "/proc/meminfo"
#define PRISM_PROC_UPTIME "/proc/uptime"
#define PRISM_PROC_LOADAVG "/proc/loadavg"

static std::uint64_t ParseProcMemKb(std::string_view line)
{
    const auto colon = line.find(':');
    if (colon == std::string_view::npos) {
        return 0;
    }

    std::istringstream iss(std::string(line.substr(colon + 1)));
    std::uint64_t kb = 0;
    iss >> kb;
    return kb;
}

static void ReadMemoryInfo(std::uint64_t &total_kb, std::uint64_t &avail_kb)
{
    std::ifstream in(PRISM_PROC_MEMINFO);
    std::string line;
    while (std::getline(in, line)) {
        if (line.starts_with("MemTotal:")) {
            total_kb = ParseProcMemKb(line);
            continue;
        }

        if (line.starts_with("MemAvailable:")) {
            avail_kb = ParseProcMemKb(line);
        }
    }
}

static std::uint64_t ReadUptimeSeconds()
{
    std::ifstream in(PRISM_PROC_UPTIME);
    double seconds = 0.0;
    in >> seconds;
    return seconds > 0.0 ? static_cast<std::uint64_t>(seconds) : 0ULL;
}

static void ReadLoadAvg(double &load_1m, double &load_5m)
{
    std::ifstream in(PRISM_PROC_LOADAVG);
    in >> load_1m >> load_5m;
}

static bool ReadCpuTempCelsius(double &out_c)
{
    std::ifstream in(PRISM_SYS_THERMAL_ZONE0);
    long millideg = 0;
    if (!(in >> millideg)) {
        return false;
    }
    out_c = static_cast<double>(millideg) / 1000.0;
    return true;
}

static std::uint32_t ReadRpiThrottledFlags()
{
    std::ifstream in(PRISM_SYS_RPI_THROTTLED);
    std::string token;
    if (!(in >> token)) {
        return 0;
    }

    try {
        return static_cast<std::uint32_t>(std::stoul(token, nullptr, 16));
    } catch (...) {
        return 0;
    }
}

constexpr std::array<MethodDescriptor, 3> kSystemMethods = {{
    {static_cast<std::uint32_t>(proto::system::Method::GetInfo), "system.get_info",
     PRISM_SVC_CAP_SYSTEM_INFO, RiskLevel::Low, CallMode::Unary, "{}",
     "{\"hostname\":\"string\",\"cpu_cores\":\"uint32\",\"memory_total_kb\":\"uint64\"}",
     "Query host hardware, kernel, memory, and uptime info"},
    {static_cast<std::uint32_t>(proto::system::Method::GetTelemetry), "system.get_telemetry",
     PRISM_SVC_CAP_SYSTEM_INFO, RiskLevel::Low, CallMode::Unary, "{}",
     "{\"cpu_temp_c\":\"number\",\"under_voltage_now\":\"bool\",\"load_avg_1m\":\"number\"}",
     "Query CPU temperature, Raspberry Pi power/throttle flags, and load average"},
    {static_cast<std::uint32_t>(proto::system::Method::GetClock), "system.get_clock", "",
     RiskLevel::Low, CallMode::Unary, "{}",
     "{\"wall_epoch_ms\":\"uint64\",\"monotonic_ms\":\"uint64\"}",
     "Query synchronized wall-clock and monotonic timestamps"},
}};

class SystemService final : public IServiceModule {
public:
    ServiceDescriptor Descriptor() const noexcept override
    {
        return {proto::system::kServiceId, proto::system::kServiceName,
                "System hardware info, clock, and Raspberry Pi thermal/power telemetry", true,
                kSystemMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::system::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 3> kHandlers = {{
            {Method::GetInfo, &SystemService::HandleGetInfo},
            {Method::GetTelemetry, &SystemService::HandleGetTelemetry},
            {Method::GetClock, &SystemService::HandleGetClock},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown system method");
    }

private:
    using MethodHandler = void (SystemService::*)(const ServiceCallContext &);

    void HandleGetInfo(const ServiceCallContext &ctx)
    {
        proto::system::InfoReply reply;
        std::array<char, 256> host_buf{};
        if (::gethostname(host_buf.data(), host_buf.size() - 1) == 0) {
            reply.hostname = host_buf.data();
        }

        utsname uts{};
        if (::uname(&uts) == 0) {
            reply.kernel_release = uts.release;
            reply.architecture = uts.machine;
        }

        reply.cpu_cores = std::thread::hardware_concurrency();
        ReadMemoryInfo(reply.memory_total_kb, reply.memory_available_kb);
        reply.uptime_sec = ReadUptimeSeconds();
        ctx.ReplyDto(reply);
    }

    void HandleGetTelemetry(const ServiceCallContext &ctx)
    {
        proto::system::TelemetryReply reply;
        reply.temp_available = ReadCpuTempCelsius(reply.cpu_temp_c);
        reply.throttled_flags = ReadRpiThrottledFlags();
        reply.under_voltage_now = (reply.throttled_flags & 0x1u) != 0u;
        reply.under_voltage_occurred = (reply.throttled_flags & 0x10000u) != 0u;
        ReadLoadAvg(reply.load_avg_1m, reply.load_avg_5m);
        ctx.ReplyDto(reply);
    }

    void HandleGetClock(const ServiceCallContext &ctx)
    {
        const auto wall = std::chrono::system_clock::now().time_since_epoch();
        const auto mono = std::chrono::steady_clock::now().time_since_epoch();

        proto::system::ClockReply reply;
        reply.wall_epoch_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(wall).count());
        reply.monotonic_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(mono).count());
        ctx.ReplyDto(reply);
    }
};

} // namespace

std::unique_ptr<IServiceModule> CreateSystemService()
{
    return std::make_unique<SystemService>();
}

} // namespace prism::svc
