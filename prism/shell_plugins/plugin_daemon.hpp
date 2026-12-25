#pragma once

#include "shell_plugin.hpp"

#include "prism/svc/transport.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace prism::shell_plugins {

struct PluginDaemonConfig {
    std::filesystem::path prismd_socket;
};

/// Pure session shell plugin host runtime.
/// Owns ONLY the prismd transport, subscription demuxing, timer ticks, and
/// plugin lifecycle dispatch — never concrete plugin state or hardware probes.
class PluginDaemon final : public IPluginHost {
public:
    PluginDaemon(PluginDaemonConfig config, std::vector<std::unique_ptr<IShellPlugin>> plugins);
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
    void EmitSignal(PluginSignal signal) override;

private:
    bool ConnectAndRegister();
    void OnServiceReply(const svc::Frame &frame);
    void OnServiceEvent(const svc::Frame &frame);
    void DispatchShellAction(const proto::shell::ActionEvent &ev);

    void SendShellRegister(const proto::shell::ShellItem &item);
    void SendShellUpdate(const proto::shell::ShellItem &item);
    void SendShellPanel(const proto::shell::ShellPanel &panel);

    PluginDaemonConfig config_;
    svc::ServiceClientConnection client_;
    std::atomic<bool> running_{false};
    std::vector<std::unique_ptr<IShellPlugin>> plugins_;

    std::uint64_t actions_sub_id_{0};
    std::uint64_t settings_sub_id_{0};
    std::uint64_t shortcuts_sub_id_{0};
};

} // namespace prism::shell_plugins
