#include "app_host_p.hpp"
#include <algorithm>
#include <ctime>

namespace prism::sdk {
namespace host_detail {
namespace {
std::optional<std::uint64_t> ThreadCpuNs() noexcept
{
    timespec value{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) != 0) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(value.tv_sec) * 1000000000 + value.tv_nsec;
}

runtime::PollWaitStats OwnerWait(const ClientApplication &frontend,
                                 const runtime::PollWaitStats &host)
{
    const auto ui = frontend.GetOwnerWaitStats();
    return {ui.duration_ns + host.duration_ns, ui.count + host.count,
            ui.zero_timeout_count + host.zero_timeout_count};
}
} // namespace

PumpProcessingTimer::PumpProcessingTimer(HostStartupStats &stats, const ClientApplication &frontend,
                                         const runtime::PollWaitStats &host_wait)
    : stats_(stats), frontend_(frontend), host_wait_(host_wait),
      wait_start_(OwnerWait(frontend, host_wait)), start_ns_(MonotonicNs()),
      cpu_start_ns_(ThreadCpuNs())
{
}

PumpProcessingTimer::~PumpProcessingTimer()
{
    const auto cpu_end = ThreadCpuNs();
    const auto elapsed = MonotonicNs() - start_ns_;
    const auto wait = OwnerWait(frontend_, host_wait_);
    const auto waited = wait.duration_ns - wait_start_.duration_ns;
    stats_.pump_wall_last_ns = elapsed;
    stats_.pump_wall_total_ns += elapsed;
    stats_.pump_wait_last_ns = waited;
    stats_.pump_wait_total_ns += waited;
    stats_.pump_poll_count += wait.count - wait_start_.count;
    stats_.pump_zero_timeout_polls += wait.zero_timeout_count - wait_start_.zero_timeout_count;
    stats_.pump_cpu_last_ns = 0;
    if (cpu_start_ns_ && cpu_end) {
        stats_.pump_cpu_last_ns = *cpu_end - *cpu_start_ns_;
        stats_.pump_cpu_total_ns += stats_.pump_cpu_last_ns;
        ++stats_.pump_cpu_sample_count;
    }

    stats_.pump_processing_last_us = (elapsed - std::min(elapsed, waited)) / 1000;
    ++stats_.pump_processing_count;
    stats_.pump_processing_total_us += stats_.pump_processing_last_us;
    stats_.pump_processing_max_us =
        std::max(stats_.pump_processing_max_us, stats_.pump_processing_last_us);
}
} // namespace host_detail

HostStartupStats AppHost::GetStartupStats() const
{
    return impl_->startup;
}

void AppHost::Impl::ObserveStartup()
{
    const auto client = frontend->GetStartupStats();
    startup.egl_init_us = client.egl_init_us;
    startup.ganesh_init_us = client.ganesh_init_us;
    startup.first_submit_build_us = client.first_submit_build_us;
    startup.first_render_us = client.first_render_us;
    startup.first_swap_us = client.first_swap_us;

    const auto now = MonotonicNs();
    if (ui.preview_submitted && !startup.preview_submitted_ns) {
        startup.preview_submitted_ns = now;
    }
    if (ui.preview_presented && !startup.preview_presented_ns) {
        startup.preview_presented_ns = now;
    }
    if (ui.master_submitted && !startup.master_submitted_ns) {
        startup.master_submitted_ns = now;
    }
    if (ui.master_presented && !startup.master_presented_ns) {
        startup.master_presented_ns = now;
    }
    if (ready && !startup.backend_ready_ns) {
        startup.backend_ready_ns = now;
    }
    if (ui.master_presented && !startup.deferred_complete_ns && installed_plan) {
        const auto deferred =
            std::count_if(installed_plan->components.begin(), installed_plan->components.end(),
                          [](const runtime::LoadUnit &unit) {
                              return unit.phase == runtime::LoadPhase::Deferred;
                          });
        if (installed_regions.size() == static_cast<std::size_t>(deferred)) {
            startup.deferred_complete_ns = now;
        }
    }
}
} // namespace prism::sdk
