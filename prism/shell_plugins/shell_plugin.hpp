#pragma once

#include "prism/protocols/shell.hpp"
#include "prism/protocols/shortcuts.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace prism::shell_plugins {

/// Host capabilities exposed to every independent built-in shell plugin.
class IPluginHost {
public:
    virtual ~IPluginHost() = default;

    virtual void RegisterShellItem(const proto::shell::ShellItem &item) = 0;
    virtual void UpdateShellItem(const proto::shell::ShellItem &item) = 0;
    virtual void UpdateShellPanel(const proto::shell::ShellPanel &panel) = 0;
    virtual void RegisterShortcut(const proto::shortcuts::ShortcutSpec &spec) = 0;

    virtual std::uint64_t CallService(svc::ServiceId service_id, std::uint32_t method_id,
                                      const std::vector<std::uint8_t> &payload) = 0;
    virtual void WriteSystemSetting(std::string_view key, std::string_view value_json) = 0;
    virtual void LaunchInstalledApp(std::string_view app_id) = 0;
    virtual void NotifyControlCenterChanged() = 0;
};

/// Modular shell plugin contract: each system capability owns its own state,
/// probes, Dock/Topbar shell items, and panel interactions.
class IShellPlugin {
public:
    virtual ~IShellPlugin() = default;

    virtual std::string_view Name() const noexcept = 0;
    virtual void OnConnect(IPluginHost &host) = 0;
    virtual bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) = 0;

    virtual bool OnServiceReply(IPluginHost &, const svc::Frame &)
    {
        return false;
    }

    virtual void OnSettingChanged(IPluginHost &, std::string_view, std::string_view)
    {
    }

    virtual bool OnShortcut(IPluginHost &, const proto::shortcuts::TriggeredEvent &)
    {
        return false;
    }
};

} // namespace prism::shell_plugins
