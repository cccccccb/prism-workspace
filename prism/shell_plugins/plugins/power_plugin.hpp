#pragma once

#include "shell_plugin.hpp"

#include <string>

namespace prism::shell_plugins {

/// Independent Power & Session plugin (`system.power`, standalone DockRight trigger).
class PowerPlugin final : public IShellPlugin {
public:
    std::string_view Name() const noexcept override
    {
        return "power";
    }

    void OnConnect(IPluginHost &host) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;

private:
    void PublishPanel(IPluginHost &host) const;

    std::string pending_confirm_;
};

} // namespace prism::shell_plugins
