#pragma once

#include "shell_plugin.hpp"
#include "system_probes.hpp"
#include "wm_status_client.hpp"

#include "prism/protocols/shell.hpp"
#include "prism/protocols/system.hpp"
#include "prism/svc/transport.hpp"

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace prism::shell_plugins {

class ControlCenterPlugin;

struct PluginDaemonConfig {
    std::filesystem::path prismd_socket;
};

class PluginDaemon final : public IPluginHost {
public:
    explicit PluginDaemon(PluginDaemonConfig config);
    ~PluginDaemon() override;

    PluginDaemon(const PluginDaemon &) = delete;
    PluginDaemon &operator=(const PluginDaemon &) = delete;

    int Run();
    void Stop() noexcept;

    // IPluginHost
    void RegisterShellItem(const proto::shell::ShellItem &item) override;
    void UpdateShellItem(const proto::shell::ShellItem &item) override;
    void UpdateShellPanel(const proto::shell::ShellPanel &panel) override;
    void RegisterShortcut(const proto::shortcuts::ShortcutSpec &spec) override;
    std::uint64_t CallService(svc::ServiceId service_id, std::uint32_t method_id,
                              const std::vector<std::uint8_t> &payload) override;
    void WriteSystemSetting(std::string_view key, std::string_view value_json) override;
    void LaunchInstalledApp(std::string_view app_id) override;
    void NotifyControlCenterChanged() override;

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

    std::vector<std::unique_ptr<IShellPlugin>> plugins_;
    ControlCenterPlugin *control_center_{nullptr};

    std::uint64_t actions_sub_id_{0};
    std::uint64_t settings_sub_id_{0};
    std::uint64_t shortcuts_sub_id_{0};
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
