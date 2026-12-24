#pragma once

#include "shell_plugin.hpp"

#include <string>

namespace prism::shell_plugins {

/// Independent audio volume & mute plugin (`dock.volume`).
class VolumePlugin final : public IShellPlugin {
public:
    std::string_view Name() const noexcept override
    {
        return "volume";
    }

    void OnConnect(IPluginHost &host) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;
    bool OnServiceReply(IPluginHost &host, const svc::Frame &frame) override;
    bool OnShortcut(IPluginHost &host, const proto::shortcuts::TriggeredEvent &ev) override;

    void SetVolume(IPluginHost &host, double percent, bool muted);
    void ToggleMute(IPluginHost &host);

    proto::shell::PanelControl BuildSliderControl() const;
    proto::shell::PanelOption BuildGridProgressOption() const;

private:
    void PublishItem(IPluginHost &host, bool register_item) const;
    static std::string FormatPct(double pct);

    std::uint64_t audio_get_req_id_{0};
    double volume_pct_{72.0};
    bool muted_{false};
};

} // namespace prism::shell_plugins
