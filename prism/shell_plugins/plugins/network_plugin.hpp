#pragma once

#include "shell_plugin.hpp"
#include "system_probes.hpp"

namespace prism::shell_plugins {

/// Independent network & Bluetooth plugin (`dock.bluetooth` + network tiles).
class NetworkPlugin final : public IShellPlugin {
public:
    std::string_view Name() const noexcept override
    {
        return "network";
    }

    void OnConnect(IPluginHost &host) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;

    void RefreshAll(IPluginHost &host);

    proto::shell::PanelControl BuildToggleGridRow() const;
    proto::shell::PanelOption BuildNetworkNavOption() const;

private:
    void PublishBluetoothItem(IPluginHost &host, bool register_item) const;

    NetworkStatus net_;
    BluetoothStatus bt_;
};

} // namespace prism::shell_plugins
