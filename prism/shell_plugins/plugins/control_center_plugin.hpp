#pragma once

#include "plugins/input_dnd_plugin.hpp"
#include "plugins/network_plugin.hpp"
#include "plugins/volume_plugin.hpp"
#include "shell_plugin.hpp"
#include "system_probes.hpp"

#include <cstdint>
#include <string>

namespace prism::shell_plugins {

/// Independent multi-page Control Center panel plugin (`system.control`),
/// composing live controls from VolumePlugin, NetworkPlugin, and InputDndPlugin.
class ControlCenterPlugin final : public IShellPlugin {
public:
    ControlCenterPlugin(VolumePlugin &volume, NetworkPlugin &network, InputDndPlugin &input_dnd);

    std::string_view Name() const noexcept override
    {
        return "control_center";
    }

    void OnConnect(IPluginHost &host) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;
    void OnSettingChanged(IPluginHost &host, std::string_view key,
                          std::string_view value_json) override;
    void OnSignal(IPluginHost &host, PluginSignal signal) override;

    void PublishPanel(IPluginHost &host) const;

private:
    VolumePlugin &volume_;
    NetworkPlugin &network_;
    InputDndPlugin &input_dnd_;

    BrightnessStatus brightness_;
    std::string color_scheme_{"dark"};
    std::uint32_t page_{0};
};

} // namespace prism::shell_plugins
