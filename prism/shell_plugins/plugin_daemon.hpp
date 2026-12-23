#pragma once

#include "system_probes.hpp"
#include "wm_status_client.hpp"

#include "prism/protocols/shell.hpp"
#include "prism/protocols/system.hpp"
#include "prism/svc/transport.hpp"

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>

namespace prism::shell_plugins {

struct PluginDaemonConfig {
    std::filesystem::path prismd_socket;
};

class PluginDaemon {
public:
    explicit PluginDaemon(PluginDaemonConfig config);
    ~PluginDaemon();

    PluginDaemon(const PluginDaemon &) = delete;
    PluginDaemon &operator=(const PluginDaemon &) = delete;

    int Run();
    void Stop() noexcept;

private:
    struct AiHistoryEntry {
        std::string timestamp;
        std::string label;
        bool active{false};
    };

    bool ConnectAndRegister();
    void OnServiceReply(const svc::Frame &frame);
    void OnServiceEvent(const svc::Frame &frame);
    void HandleShellAction(const proto::shell::ActionEvent &ev);

    void RefreshClock(bool force);
    void RefreshAiPresence(bool force);
    void RefreshSystemStatus(bool force);
    void RequestSystemQueries();

    void PublishClockPanel();
    void PublishAiItemAndPanel(bool register_item);
    void PublishStatusItemAndPanel(bool register_item);

    void SendShellRegister(const proto::shell::ShellItem &item);
    void SendShellUpdate(const proto::shell::ShellItem &item);
    void SendShellPanel(const proto::shell::ShellPanel &panel);

    PluginDaemonConfig config_;
    svc::ServiceClientConnection client_;
    std::atomic<bool> running_{false};

    std::uint64_t actions_sub_id_{0};
    std::uint64_t sys_info_req_id_{0};
    std::uint64_t sys_telemetry_req_id_{0};

    std::string last_clock_label_;
    std::string last_clock_date_;

    WmStatusSnapshot wm_status_;
    std::deque<AiHistoryEntry> ai_history_;
    bool last_ai_active_{false};
    std::string last_ai_label_;

    proto::system::InfoReply sys_info_;
    proto::system::TelemetryReply sys_telemetry_;
    bool has_sys_info_{false};
    bool has_sys_telemetry_{false};
    NetworkStatus net_status_;
    PowerStatus power_status_;
    std::string last_status_sig_;
};

} // namespace prism::shell_plugins
