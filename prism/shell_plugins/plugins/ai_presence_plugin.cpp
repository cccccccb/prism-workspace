#include "plugins/ai_presence_plugin.hpp"

#include "system_probes.hpp"

#include <string_view>
#include <utility>

namespace prism::shell_plugins {

namespace {

constexpr std::string_view kAiItemId = "system.ai";
constexpr std::size_t kMaxAiHistory = 8U;
constexpr std::uint64_t kPollIntervalMs = 1000U;

} // namespace

void AiPresencePlugin::OnConnect(IPluginHost &host)
{
    last_tick_ms_ = 0U;
    wm_status_ = QueryWmStatus();
    last_ai_active_ = wm_status_.ai_active;
    last_ai_label_ = wm_status_.ai_activity_label;
    PublishItemAndPanel(host, true);
}

void AiPresencePlugin::OnTick(IPluginHost &host, std::uint64_t now_ms)
{
    if (last_tick_ms_ == 0U || now_ms >= last_tick_ms_ + kPollIntervalMs) {
        last_tick_ms_ = now_ms;
        Refresh(host, false);
    }
}

bool AiPresencePlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id != kAiItemId) {
        return false;
    }
    if (ev.action == "clear_ai_history" ||
        (ev.action == "header_action" && ev.control_id == "clear_ai_history")) {
        ai_history_.clear();
        PublishItemAndPanel(host, false);
        return true;
    }
    if (ev.action == "opened") {
        wm_status_ = QueryWmStatus();
        PublishItemAndPanel(host, false);
    }
    return true;
}

void AiPresencePlugin::Refresh(IPluginHost &host, bool force)
{
    const WmStatusSnapshot next = QueryWmStatus();
    const bool state_changed =
        (next.ai_active != last_ai_active_) || (next.ai_activity_label != last_ai_label_);
    const bool meta_changed =
        (next.theme_id != wm_status_.theme_id) || (next.color_scheme != wm_status_.color_scheme) ||
        (next.motion_id != wm_status_.motion_id) || (next.window_count != wm_status_.window_count);

    wm_status_ = next;
    if (state_changed) {
        last_ai_active_ = next.ai_active;
        last_ai_label_ = next.ai_activity_label;
        if (next.ai_active) {
            AiHistoryEntry entry;
            entry.timestamp = FormatLocalTime("%H:%M:%S");
            entry.label =
                next.ai_activity_label.empty() ? "Operating desktop" : next.ai_activity_label;
            entry.active = true;
            ai_history_.push_front(std::move(entry));
            while (ai_history_.size() > kMaxAiHistory) {
                ai_history_.pop_back();
            }
        }
    }

    if (force || state_changed || meta_changed) {
        PublishItemAndPanel(host, false);
    }
}

void AiPresencePlugin::PublishItemAndPanel(IPluginHost &host, bool register_item) const
{
    proto::shell::ShellItem item;
    item.item_id = std::string(kAiItemId);
    item.slot = proto::shell::Slot::TopbarAi;
    item.order = 10;
    item.kind = proto::shell::ItemKind::AiFilament;
    item.icon = "sparkle";
    item.label =
        wm_status_.ai_active
            ? (wm_status_.ai_activity_label.empty() ? "AI Active" : wm_status_.ai_activity_label)
            : "";
    item.label_motion = proto::shell::TextMotion::CrossSlide;
    item.sublabel = wm_status_.ai_active ? "Operating" : "Standby";
    item.tooltip = wm_status_.ai_active ? ("Prism AI · " + item.label) : "Prism AI · Standby";
    item.tone = wm_status_.ai_active ? proto::shell::Tone::Ai : proto::shell::Tone::Normal;
    item.active = wm_status_.ai_active;
    item.visible = true;
    item.has_panel = true;
    item.panel_title = "Prism AI Presence";
    item.panel_width = 340U;

    if (register_item) {
        host.RegisterShellItem(item);
    } else {
        host.UpdateShellItem(item);
    }

    proto::shell::ShellPanel panel;
    panel.item_id = std::string(kAiItemId);
    panel.title = "Prism AI Presence";
    panel.subtitle = wm_status_.ai_active ? "Active · Aurora Engaged" : "Standby · MCP Ready";
    panel.width = 340U;
    if (!ai_history_.empty()) {
        panel.header_action_id = "clear_ai_history";
        panel.header_action_label = "Clear";
    }

    proto::shell::PanelControl status_row;
    status_row.control_id = "ai_state";
    status_row.kind = proto::shell::ControlKind::InfoRow;
    status_row.icon = "sparkle";
    status_row.title = "Status";
    status_row.value_text = wm_status_.ai_active ? item.label : "Idle";
    status_row.tone = wm_status_.ai_active ? proto::shell::Tone::Ai : proto::shell::Tone::Normal;
    panel.controls.push_back(std::move(status_row));

    proto::shell::PanelControl theme_row;
    theme_row.control_id = "session_style";
    theme_row.kind = proto::shell::ControlKind::InfoRow;
    theme_row.icon = "brush";
    theme_row.title = "Appearance";
    theme_row.value_text =
        wm_status_.theme_id.empty()
            ? "glass / dark"
            : (wm_status_.theme_id + " / " +
               (wm_status_.color_scheme.empty() ? "dark" : wm_status_.color_scheme));
    panel.controls.push_back(std::move(theme_row));

    proto::shell::PanelControl motion_row;
    motion_row.control_id = "session_motion";
    motion_row.kind = proto::shell::ControlKind::InfoRow;
    motion_row.icon = "activity";
    motion_row.title = "Motion Pack";
    motion_row.value_text = wm_status_.motion_id.empty() ? "prism" : wm_status_.motion_id;
    panel.controls.push_back(std::move(motion_row));

    proto::shell::PanelControl sep;
    sep.control_id = "sep_ai";
    sep.kind = proto::shell::ControlKind::Separator;
    panel.controls.push_back(std::move(sep));

    proto::shell::PanelControl hist_hdr;
    hist_hdr.control_id = "hdr_ai_hist";
    hist_hdr.kind = proto::shell::ControlKind::Header;
    hist_hdr.title = "Recent AI Activity";
    hist_hdr.value_text = std::to_string(ai_history_.size());
    panel.controls.push_back(std::move(hist_hdr));

    if (ai_history_.empty()) {
        proto::shell::PanelControl empty;
        empty.control_id = "ai_empty";
        empty.kind = proto::shell::ControlKind::EmptyState;
        empty.icon = "sparkle";
        empty.title = "No recent AI actions";
        empty.subtitle = "MCP and AI operations will illuminate the top Aurora ribbon.";
        panel.controls.push_back(std::move(empty));
    } else {
        for (std::size_t i = 0U; i < ai_history_.size(); ++i) {
            const auto &entry = ai_history_[i];
            proto::shell::PanelControl row;
            row.control_id = "ai_h_" + std::to_string(i);
            row.kind = proto::shell::ControlKind::InfoRow;
            row.icon = "sparkle";
            row.title = entry.label;
            row.value_text = entry.timestamp;
            row.tone = (i == 0U && wm_status_.ai_active) ? proto::shell::Tone::Ai
                                                         : proto::shell::Tone::Normal;
            panel.controls.push_back(std::move(row));
        }
    }

    host.UpdateShellPanel(panel);
}

} // namespace prism::shell_plugins
