#include "app_host_p.hpp"
#include "client_application_p.hpp"
#include <cassert>
#include <iostream>
#include <sys/eventfd.h>

using namespace prism;

int main()
{
    sdk::ClientConfig config;
    config.font_path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
    sdk::ClientApplication app(config);
    assert(app.FrontendReady());

    sdk::HostStartupStats stats;
    runtime::PollWaitStats host_wait;
    {
        sdk::host_detail::PumpProcessingTimer timer(stats, app, host_wait);
        assert(runtime::PollWithStats({}, 20, host_wait) == 0);
        assert(runtime::PollWithStats({}, 20, app.impl_->owner_wait_stats) == 0);
        // An asynchronously observed render wait must never be subtracted
        // from this owner's wall interval, even if it exceeds that interval.
        app.impl_->platform_status.wait_duration_ns += 10000000000;
    }
    assert(stats.pump_processing_count == 1 && stats.pump_cpu_sample_count == 1);
    assert(stats.pump_poll_count == 2 && stats.pump_zero_timeout_polls == 0);
    assert(stats.pump_wait_last_ns == host_wait.duration_ns + app.GetOwnerWaitStats().duration_ns);
    assert(stats.pump_wait_last_ns >= 30000000);
    assert(stats.pump_wall_last_ns >= stats.pump_wait_last_ns);
    assert(stats.pump_processing_last_us ==
           (stats.pump_wall_last_ns - stats.pump_wait_last_ns) / 1000);
    assert(stats.pump_cpu_last_ns > 0 && stats.pump_cpu_last_ns <= stats.pump_wall_last_ns);
    assert(stats.pump_wall_total_ns == stats.pump_wall_last_ns);
    assert(stats.pump_wait_total_ns == stats.pump_wait_last_ns);
    assert(stats.pump_cpu_total_ns == stats.pump_cpu_last_ns);

    const auto previous = stats;
    const int fd = eventfd(1, EFD_CLOEXEC | EFD_NONBLOCK);
    assert(fd >= 0);
    pollfd source{fd, POLLIN, 0};
    {
        sdk::host_detail::PumpProcessingTimer timer(stats, app, host_wait);
        assert(runtime::PollWithStats(std::span(&source, 1), 0, host_wait) == 1);
        assert(source.revents & POLLIN);
    }
    assert(stats.pump_processing_count == 2 && stats.pump_cpu_sample_count == 2);
    assert(stats.pump_poll_count == 3 && stats.pump_zero_timeout_polls == 1);
    assert(stats.pump_wall_total_ns == previous.pump_wall_total_ns + stats.pump_wall_last_ns);
    assert(stats.pump_wait_total_ns == previous.pump_wait_total_ns + stats.pump_wait_last_ns);
    assert(stats.pump_cpu_total_ns == previous.pump_cpu_total_ns + stats.pump_cpu_last_ns);
    std::uint64_t value{};
    assert(read(fd, &value, sizeof(value)) == sizeof(value) && value == 1);
    close(fd);

    std::cout << "Owner wall/poll/thread CPU accounting and render-wait isolation passed\n";
}
