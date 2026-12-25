#pragma once

#include "shell_plugin.hpp"
#include "system_probes.hpp"

#include "prism/protocols/system.hpp"

#include <cstdint>
#include <string>

namespace prism::shell_plugins {

/// Independent Topbar system health status pill & telemetry panel plugin (`system.status`).
/// Consumes normalized thermal/power/battery telemetry exclusively from `prism.system`.
class SystemHealthPlugin final : public IShellPlugin {
public:
    std::string_view Name() const noexcept override
    {
        return "system_health";
    }

    void OnConnect(IPluginHost &host) override;
    void OnTick(IPluginHost &host, std::uint64_t now_ms) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;
    bool OnServiceReply(IPluginHost &host, const svc::Frame &frame) override;

private:
    void RequestSystemQueries(IPluginHost &host);
    void Refresh(IPluginHost &host, bool force);
    void PublishItemAndPanel(IPluginHost &host, bool register_item) const;

    std::uint64_t sys_info_req_id_{0};
    std::uint64_t sys_telemetry_req_id_{0};
    std::uint64_t last_tick_ms_{0};

    proto::system::InfoReply sys_info_;
    proto::system::TelemetryReply sys_telemetry_;
    bool has_sys_info_{false};
    bool has_sys_telemetry_{false};

    NetworkStatus net_status_;
    std::string last_status_sig_;
};

} // namespace prism::shell_plugins
