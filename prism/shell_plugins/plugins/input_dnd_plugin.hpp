#pragma once

#include "shell_plugin.hpp"

#include <string>

namespace prism::shell_plugins {

/// Independent Input Method (`dock.input`) & Focus/DND (`dock.dnd`) plugin.
class InputDndPlugin final : public IShellPlugin {
public:
    std::string_view Name() const noexcept override
    {
        return "input_dnd";
    }

    void OnConnect(IPluginHost &host) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;
    bool OnServiceReply(IPluginHost &host, const svc::Frame &frame) override;
    void OnSettingChanged(IPluginHost &host, std::string_view key,
                          std::string_view value_json) override;
    bool OnShortcut(IPluginHost &host, const proto::shortcuts::TriggeredEvent &ev) override;

    void ToggleInputLayout(IPluginHost &host);
    void ToggleDnd(IPluginHost &host);

    const std::string &InputLayout() const noexcept
    {
        return input_layout_;
    }

    bool DndEnabled() const noexcept
    {
        return dnd_enabled_;
    }

private:
    void PublishItems(IPluginHost &host, bool register_items) const;

    std::uint64_t dnd_get_req_id_{0};
    std::uint64_t input_get_req_id_{0};
    std::string input_layout_{"EN"};
    bool dnd_enabled_{false};
};

} // namespace prism::shell_plugins
