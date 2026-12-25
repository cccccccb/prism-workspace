#include "hardware_telemetry.hpp"

#include "prism/protocols/system_descriptor.hpp"
#include "prism/svc/service_module.hpp"

#include <array>
#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/utsname.h>
#include <thread>
#include <unistd.h>
#include <utility>

namespace prism::svc {

namespace {

constexpr const char *kProcMemInfoPath = "/proc/meminfo";
constexpr const char *kProcUptimePath = "/proc/uptime";

std::uint64_t ParseProcMemKb(std::string_view line)
{
    const auto colon = line.find(':');
    if (colon == std::string_view::npos) {
        return 0ULL;
    }

    std::istringstream iss(std::string(line.substr(colon + 1U)));
    std::uint64_t kb = 0ULL;
    iss >> kb;
    return kb;
}

void ReadMemoryInfo(std::uint64_t &total_kb, std::uint64_t &avail_kb)
{
    std::ifstream in(kProcMemInfoPath);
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

std::uint64_t ReadUptimeSeconds()
{
    std::ifstream in(kProcUptimePath);
    double seconds = 0.0;
    in >> seconds;
    return seconds > 0.0 ? static_cast<std::uint64_t>(seconds) : 0ULL;
}

class SystemService final : public IServiceModule {
public:
    explicit SystemService(std::vector<std::filesystem::path> hardware_dirs)
        : telemetry_(std::move(hardware_dirs))
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return proto::system::kServiceDescriptor;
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
        if (::gethostname(host_buf.data(), host_buf.size() - 1U) == 0) {
            reply.hostname = host_buf.data();
        }

        utsname uts{};
        if (::uname(&uts) == 0) {
            reply.kernel_release = uts.release;
            reply.architecture = uts.machine;
        }

        reply.board_model = telemetry_.BoardModel();
        reply.cpu_cores = std::thread::hardware_concurrency();
        ReadMemoryInfo(reply.memory_total_kb, reply.memory_available_kb);
        reply.uptime_sec = ReadUptimeSeconds();
        ctx.ReplyDto(reply);
    }

    void HandleGetTelemetry(const ServiceCallContext &ctx)
    {
        ctx.ReplyDto(telemetry_.Sample());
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

    HardwareTelemetryAggregator telemetry_;
};

} // namespace

std::unique_ptr<IServiceModule>
CreateSystemService(std::vector<std::filesystem::path> hardware_dirs)
{
    return std::make_unique<SystemService>(std::move(hardware_dirs));
}

} // namespace prism::svc
