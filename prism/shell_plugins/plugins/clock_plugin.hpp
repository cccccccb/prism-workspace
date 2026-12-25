#pragma once

#include "shell_plugin.hpp"

#include "prism/protocols/system.hpp"

#include <cstdint>
#include <string>

namespace prism::shell_plugins {

/// Independent Topbar clock and system overview plugin (`system.clock`).
class ClockPlugin final : public IShellPlugin {
public:
    std::string_view Name() const noexcept override
    {
        return "clock";
    }

    void OnConnect(IPluginHost &host) override;
    void OnTick(IPluginHost &host, std::uint64_t now_ms) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;
    bool OnServiceReply(IPluginHost &host, const svc::Frame &frame) override;

private:
    void RequestSystemInfo(IPluginHost &host);
    void Refresh(IPluginHost &host, bool register_item);
    void PublishPanel(IPluginHost &host) const;

    std::uint64_t sys_info_req_id_{0};
    std::uint64_t last_clock_tick_ms_{0};
    std::uint64_t last_info_tick_ms_{0};
    std::string last_clock_label_;
    std::string last_clock_date_;
    proto::system::InfoReply sys_info_;
    bool has_sys_info_{false};
};

} // namespace prism::shell_plugins
