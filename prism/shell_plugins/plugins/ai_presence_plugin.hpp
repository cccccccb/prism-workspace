#pragma once

#include "shell_plugin.hpp"
#include "wm_status_client.hpp"

#include <cstdint>
#include <deque>
#include <string>

namespace prism::shell_plugins {

/// Independent Topbar AI presence & activity filament plugin (`system.ai`).
class AiPresencePlugin final : public IShellPlugin {
public:
    std::string_view Name() const noexcept override
    {
        return "ai_presence";
    }

    void OnConnect(IPluginHost &host) override;
    void OnTick(IPluginHost &host, std::uint64_t now_ms) override;
    bool OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev) override;

private:
    struct AiHistoryEntry {
        std::string timestamp;
        std::string label;
        bool active{false};
    };

    void Refresh(IPluginHost &host, bool force);
    void PublishItemAndPanel(IPluginHost &host, bool register_item) const;

    std::uint64_t last_tick_ms_{0};
    WmStatusSnapshot wm_status_;
    std::deque<AiHistoryEntry> ai_history_;
    bool last_ai_active_{false};
    std::string last_ai_label_;
};

} // namespace prism::shell_plugins
