#include "plugin_daemon.hpp"

#include "plugins/control_center_plugin.hpp"
#include "plugins/input_dnd_plugin.hpp"
#include "plugins/network_plugin.hpp"
#include "plugins/power_plugin.hpp"
#include "plugins/volume_plugin.hpp"

#include "prism/protocols/apps.hpp"
#include "prism/protocols/audio.hpp"
#include "prism/protocols/settings.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <poll.h>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace prism::shell_plugins {

namespace {

constexpr std::string_view kClockItemId = "system.clock";
constexpr std::string_view kAiItemId = "system.ai";
constexpr std::string_view kStatusItemId = "system.status";
constexpr std::size_t kMaxAiHistory = 8U;

std::uint64_t NowMonotonicMs() noexcept
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

} // namespace

PluginDaemon::PluginDaemon(PluginDaemonConfig config) : config_(std::move(config))
{
    auto volume = std::make_unique<VolumePlugin>();
    auto network = std::make_unique<NetworkPlugin>();
    auto input_dnd = std::make_unique<InputDndPlugin>();
    auto control_center = std::make_unique<ControlCenterPlugin>(*volume, *network, *input_dnd);
    auto power = std::make_unique<PowerPlugin>();

    control_center_ = control_center.get();
    plugins_.push_back(std::move(volume));
    plugins_.push_back(std::move(network));
    plugins_.push_back(std::move(input_dnd));
    plugins_.push_back(std::move(control_center));
    plugins_.push_back(std::move(power));
}

PluginDaemon::~PluginDaemon()
{
    Stop();
    client_.Disconnect();
}

void PluginDaemon::Stop() noexcept
{
    running_.store(false);
}

void PluginDaemon::RegisterShellItem(const proto::shell::ShellItem &item)
{
    SendShellRegister(item);
}

void PluginDaemon::UpdateShellItem(const proto::shell::ShellItem &item)
{
    SendShellUpdate(item);
}

void PluginDaemon::UpdateShellPanel(const proto::shell::ShellPanel &panel)
{
    SendShellPanel(panel);
}

void PluginDaemon::RegisterShortcut(const proto::shortcuts::ShortcutSpec &spec)
{
    if (!client_.Connected()) {
        return;
    }
    proto::shortcuts::Register req;
    req.items.push_back(spec);
    (void)client_.SendCall(proto::shortcuts::kServiceId,
                           static_cast<std::uint32_t>(proto::shortcuts::Method::Register),
                           proto::EncodeDto(req),
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

std::uint64_t PluginDaemon::CallService(svc::ServiceId service_id, std::uint32_t method_id,
                                        const std::vector<std::uint8_t> &payload)
{
    if (!client_.Connected()) {
        return 0;
    }
    const std::uint64_t req_id = client_.SendCall(
        service_id, method_id, payload, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
    return req_id;
}

void PluginDaemon::WriteSystemSetting(std::string_view key, std::string_view value_json)
{
    if (!client_.Connected() || key.empty()) {
        return;
    }
    proto::settings::Set req;
    req.key.assign(key);
    req.value_json.assign(value_json);
    (void)client_.SendCall(
        proto::settings::kServiceId, static_cast<std::uint32_t>(proto::settings::Method::Set),
        proto::EncodeDto(req), static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::LaunchInstalledApp(std::string_view app_id)
{
    if (!client_.Connected() || app_id.empty()) {
        return;
    }
    proto::apps::Launch req;
    req.app_id.assign(app_id);
    (void)client_.SendCall(
        proto::apps::kServiceId, static_cast<std::uint32_t>(proto::apps::Method::Launch),
        proto::EncodeDto(req), static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::NotifyControlCenterChanged()
{
    if (control_center_) {
        control_center_->PublishPanel(*this);
    }
}

bool PluginDaemon::ConnectAndRegister()
{
    actions_sub_id_ = 0;
    settings_sub_id_ = 0;
    shortcuts_sub_id_ = 0;
    sys_info_req_id_ = 0;
    sys_telemetry_req_id_ = 0;
    last_clock_label_.clear();
    last_status_sig_.clear();

    client_.SetHandlers(std::bind_front(&PluginDaemon::OnServiceReply, this),
                        std::bind_front(&PluginDaemon::OnServiceEvent, this));

    if (!client_.Connect(config_.prismd_socket)) {
        return false;
    }

    const auto watch_actions = proto::EncodeDto(proto::shell::WatchActions{});
    actions_sub_id_ = client_.SendSubscribe(
        proto::shell::kServiceId, static_cast<std::uint32_t>(proto::shell::Topic::ActionEvents),
        watch_actions, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    proto::settings::WatchChanged watch_settings;
    watch_settings.prefix = "system.";
    settings_sub_id_ = client_.SendSubscribe(
        proto::settings::kServiceId, static_cast<std::uint32_t>(proto::settings::Topic::Changed),
        proto::EncodeDto(watch_settings), static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    shortcuts_sub_id_ =
        client_.SendSubscribe(proto::shortcuts::kServiceId,
                              static_cast<std::uint32_t>(proto::shortcuts::Topic::TriggeredEvents),
                              proto::EncodeDto(proto::shortcuts::WatchTriggered{}),
                              static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    net_status_ = ProbeNetwork();
    power_status_ = ProbePower();
    wm_status_ = QueryWmStatus();
    last_ai_active_ = wm_status_.ai_active;
    last_ai_label_ = wm_status_.ai_activity_label;

    RefreshClock(true);
    PublishAiItemAndPanel(true);
    PublishStatusItemAndPanel(true);
    for (auto &plugin : plugins_) {
        plugin->OnConnect(*this);
    }
    RequestSystemQueries();

    return client_.Flush();
}

void PluginDaemon::OnServiceReply(const svc::Frame &frame)
{
    if (frame.header.status_code != static_cast<std::uint32_t>(svc::Status::Ok)) {
        const bool optional_audio_absent =
            frame.header.service_id == static_cast<std::uint32_t>(proto::audio::kServiceId) &&
            frame.header.status_code == static_cast<std::uint32_t>(svc::Status::NotFound);
        if (!optional_audio_absent) {
            std::cerr << "prism-shell-plugins: service call failed (service="
                      << frame.header.service_id << ", method=" << frame.header.method_id
                      << ", status=" << frame.header.status_code << ")\n";
        }
        return;
    }

    if (sys_info_req_id_ != 0U && frame.header.req_id == sys_info_req_id_) {
        sys_info_req_id_ = 0U;
        if (proto::DecodeDto(frame.payload, sys_info_)) {
            has_sys_info_ = true;
            PublishClockPanel();
            PublishStatusItemAndPanel(false);
        }
        return;
    }

    if (sys_telemetry_req_id_ != 0U && frame.header.req_id == sys_telemetry_req_id_) {
        sys_telemetry_req_id_ = 0U;
        if (proto::DecodeDto(frame.payload, sys_telemetry_)) {
            has_sys_telemetry_ = true;
            PublishStatusItemAndPanel(false);
        }
        return;
    }

    for (auto &plugin : plugins_) {
        if (plugin->OnServiceReply(*this, frame)) {
            return;
        }
    }
}

void PluginDaemon::OnServiceEvent(const svc::Frame &frame)
{
    if (actions_sub_id_ != 0U && frame.header.req_id == actions_sub_id_) {
        proto::shell::ActionEvent ev;
        if (proto::DecodeDto(frame.payload, ev)) {
            HandleShellAction(ev);
        }
        return;
    }

    if (settings_sub_id_ != 0U && frame.header.req_id == settings_sub_id_) {
        proto::settings::ChangedEvent ev;
        if (proto::DecodeDto(frame.payload, ev)) {
            for (auto &plugin : plugins_) {
                plugin->OnSettingChanged(*this, ev.key, ev.value_json);
            }
        }
        return;
    }

    if (shortcuts_sub_id_ != 0U && frame.header.req_id == shortcuts_sub_id_) {
        proto::shortcuts::TriggeredEvent ev;
        if (proto::DecodeDto(frame.payload, ev)) {
            for (auto &plugin : plugins_) {
                if (plugin->OnShortcut(*this, ev)) {
                    return;
                }
            }
        }
    }
}

void PluginDaemon::HandleShellAction(const proto::shell::ActionEvent &ev)
{
    for (auto &plugin : plugins_) {
        if (plugin->OnAction(*this, ev)) {
            return;
        }
    }

    if (ev.item_id == kClockItemId && ev.action == "opened") {
        RequestSystemQueries();
        PublishClockPanel();
        return;
    }

    if (ev.item_id == kAiItemId) {
        if (ev.action == "clear_ai_history" ||
            (ev.action == "header_action" && ev.control_id == "clear_ai_history")) {
            ai_history_.clear();
            PublishAiItemAndPanel(false);
            return;
        }
        if (ev.action == "opened") {
            wm_status_ = QueryWmStatus();
            PublishAiItemAndPanel(false);
            return;
        }
    }

    if (ev.item_id == kStatusItemId && ev.action == "opened") {
        net_status_ = ProbeNetwork();
        power_status_ = ProbePower();
        RequestSystemQueries();
        PublishStatusItemAndPanel(false);
    }
}

void PluginDaemon::RequestSystemQueries()
{
    if (!client_.Connected()) {
        return;
    }

    const auto empty_info = proto::EncodeDto(proto::system::GetInfo{});
    sys_info_req_id_ = client_.SendCall(
        proto::system::kServiceId, static_cast<std::uint32_t>(proto::system::Method::GetInfo),
        empty_info, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    const auto empty_tel = proto::EncodeDto(proto::system::GetTelemetry{});
    sys_telemetry_req_id_ = client_.SendCall(
        proto::system::kServiceId, static_cast<std::uint32_t>(proto::system::Method::GetTelemetry),
        empty_tel, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    (void)client_.Flush();
}

void PluginDaemon::RefreshClock(bool force)
{
    const std::string date_short = FormatLocalTime("%b %d");
    const std::string time_short = FormatLocalTime("%H:%M");
    const std::string label_sig = date_short + " " + time_short;
    const std::string full_date = FormatLocalTime("%A, %b %d, %Y");
    if (!force && label_sig == last_clock_label_ && full_date == last_clock_date_) {
        return;
    }

    last_clock_label_ = label_sig;
    last_clock_date_ = full_date;

    proto::shell::ShellItem item;
    item.item_id = std::string(kClockItemId);
    item.slot = proto::shell::Slot::TopbarCenter;
    item.order = 0;
    item.kind = proto::shell::ItemKind::StatusPill;
    item.sublabel = date_short;
    item.label = time_short;
    item.label_motion = proto::shell::TextMotion::NumericRoll;
    item.tooltip = full_date;
    item.has_panel = true;
    item.panel_title = "Date & System";
    item.panel_width = 320U;

    if (force) {
        SendShellRegister(item);
    } else {
        SendShellUpdate(item);
    }
    PublishClockPanel();
}

void PluginDaemon::PublishClockPanel()
{
    proto::shell::ShellPanel panel;
    panel.item_id = std::string(kClockItemId);
    panel.title = last_clock_date_.empty() ? FormatLocalTime("%A, %b %d, %Y") : last_clock_date_;
    panel.subtitle = FormatLocalTime("%H:%M %Z");
    panel.width = 320U;

    proto::shell::PanelControl hdr;
    hdr.control_id = "hdr_sys";
    hdr.kind = proto::shell::ControlKind::Header;
    hdr.title = "System Overview";
    hdr.value_text = has_sys_info_ ? sys_info_.architecture : "";
    panel.controls.push_back(std::move(hdr));

    proto::shell::PanelControl host_row;
    host_row.control_id = "host";
    host_row.kind = proto::shell::ControlKind::InfoRow;
    host_row.icon = "monitor";
    host_row.title = "Host";
    host_row.value_text =
        has_sys_info_ && !sys_info_.hostname.empty() ? sys_info_.hostname : "Prism";
    panel.controls.push_back(std::move(host_row));

    proto::shell::PanelControl kernel_row;
    kernel_row.control_id = "kernel";
    kernel_row.kind = proto::shell::ControlKind::InfoRow;
    kernel_row.icon = "terminal";
    kernel_row.title = "Kernel";
    kernel_row.value_text =
        has_sys_info_ && !sys_info_.kernel_release.empty() ? sys_info_.kernel_release : "Linux";
    panel.controls.push_back(std::move(kernel_row));

    proto::shell::PanelControl uptime_row;
    uptime_row.control_id = "uptime";
    uptime_row.kind = proto::shell::ControlKind::InfoRow;
    uptime_row.icon = "clock";
    uptime_row.title = "Uptime";
    uptime_row.value_text = has_sys_info_ ? FormatUptime(sys_info_.uptime_sec) : "—";
    panel.controls.push_back(std::move(uptime_row));

    SendShellPanel(panel);
}

void PluginDaemon::RefreshAiPresence(bool force)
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
        PublishAiItemAndPanel(false);
    }
}

void PluginDaemon::PublishAiItemAndPanel(bool register_item)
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
        SendShellRegister(item);
    } else {
        SendShellUpdate(item);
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
        for (std::size_t i = 0; i < ai_history_.size(); ++i) {
            const auto &entry = ai_history_[i];
            proto::shell::PanelControl row;
            row.control_id = "ai_h_" + std::to_string(i);
            row.kind = proto::shell::ControlKind::InfoRow;
            row.icon = "sparkle";
            row.title = entry.label;
            row.value_text = entry.timestamp;
            row.tone = (i == 0 && wm_status_.ai_active) ? proto::shell::Tone::Ai
                                                        : proto::shell::Tone::Normal;
            panel.controls.push_back(std::move(row));
        }
    }

    SendShellPanel(panel);
}

void PluginDaemon::RefreshSystemStatus(bool force)
{
    net_status_ = ProbeNetwork();
    power_status_ = ProbePower();
    RequestSystemQueries();

    const std::string sig =
        std::string(net_status_.online ? "1" : "0") + "|" + net_status_.interface_name + "|" +
        std::to_string(power_status_.capacity_pct) + "|" + power_status_.status_text;
    if (force || sig != last_status_sig_) {
        last_status_sig_ = sig;
        PublishStatusItemAndPanel(false);
    }
}

void PluginDaemon::PublishStatusItemAndPanel(bool register_item)
{
    const bool hot_danger =
        has_sys_telemetry_ && sys_telemetry_.temp_available && sys_telemetry_.cpu_temp_c >= 82.0;
    const bool hot_warn =
        has_sys_telemetry_ && sys_telemetry_.temp_available && sys_telemetry_.cpu_temp_c >= 75.0;
    const bool under_volt = has_sys_telemetry_ && sys_telemetry_.under_voltage_now;
    const bool low_batt_danger =
        power_status_.has_battery && !power_status_.charging && power_status_.capacity_pct <= 10;
    const bool low_batt_warn =
        power_status_.has_battery && !power_status_.charging && power_status_.capacity_pct <= 20;

    proto::shell::Tone tone = proto::shell::Tone::Success;
    std::string alert_label;
    if (under_volt) {
        tone = proto::shell::Tone::Danger;
        alert_label = "Low Power";
    } else if (hot_danger) {
        tone = proto::shell::Tone::Danger;
        alert_label = FormatTemp(sys_telemetry_.cpu_temp_c);
    } else if (low_batt_danger) {
        tone = proto::shell::Tone::Danger;
        alert_label = std::to_string(power_status_.capacity_pct) + "%";
    } else if (!net_status_.online) {
        tone = proto::shell::Tone::Warning;
        alert_label = "Offline";
    } else if (hot_warn) {
        tone = proto::shell::Tone::Warning;
        alert_label = FormatTemp(sys_telemetry_.cpu_temp_c);
    } else if (low_batt_warn) {
        tone = proto::shell::Tone::Warning;
        alert_label = std::to_string(power_status_.capacity_pct) + "%";
    }

    proto::shell::ShellItem item;
    item.item_id = std::string(kStatusItemId);
    item.slot = proto::shell::Slot::TopbarRight;
    item.order = 200;
    item.kind =
        alert_label.empty() ? proto::shell::ItemKind::IconOnly : proto::shell::ItemKind::StatusPill;
    item.icon = !net_status_.online ? "wifi-off" : (power_status_.has_battery ? "battery" : "wifi");
    item.label = alert_label;
    item.tooltip =
        net_status_.online ? ("Network: " + net_status_.interface_name) : "Network offline";
    item.tone = tone;
    item.active = (tone == proto::shell::Tone::Warning || tone == proto::shell::Tone::Danger);
    item.visible = true;
    item.has_panel = true;
    item.panel_title = "System Health";
    item.panel_width = 336U;

    if (register_item) {
        SendShellRegister(item);
    } else {
        SendShellUpdate(item);
    }

    proto::shell::ShellPanel panel;
    panel.item_id = std::string(kStatusItemId);
    panel.title = "System Health";
    panel.subtitle =
        (tone == proto::shell::Tone::Success) ? "All systems nominal" : "Attention required";
    panel.width = 336U;

    proto::shell::PanelControl tiles;
    tiles.control_id = "stat_tiles";
    tiles.kind = proto::shell::ControlKind::StatTiles;
    tiles.tone = tone;
    tiles.options.push_back(
        {"net", "Network", net_status_.online ? (net_status_.interface_name + " · Up") : "Offline",
         net_status_.online ? "wifi" : "wifi-off", net_status_.online});
    tiles.options.push_back(
        {"power", "Power",
         power_status_.has_battery
             ? (std::to_string(power_status_.capacity_pct) + "% · " + power_status_.status_text)
             : "AC Power",
         power_status_.has_battery ? "battery" : "power", false});
    panel.controls.push_back(std::move(tiles));

    proto::shell::PanelControl cpu_bar;
    cpu_bar.control_id = "thermal";
    cpu_bar.kind = proto::shell::ControlKind::MetricBar;
    cpu_bar.icon = "cpu";
    cpu_bar.title = "CPU Thermal";
    cpu_bar.value_text = (has_sys_telemetry_ && sys_telemetry_.temp_available)
                             ? FormatTemp(sys_telemetry_.cpu_temp_c)
                             : "N/A";
    cpu_bar.min_value = 0.0;
    cpu_bar.max_value = 100.0;
    cpu_bar.number_value = (has_sys_telemetry_ && sys_telemetry_.temp_available)
                               ? std::clamp(sys_telemetry_.cpu_temp_c, 0.0, 100.0)
                               : 0.0;
    cpu_bar.tone = hot_danger
                       ? proto::shell::Tone::Danger
                       : (hot_warn ? proto::shell::Tone::Warning : proto::shell::Tone::Success);
    panel.controls.push_back(std::move(cpu_bar));

    double mem_pct = 0.0;
    if (has_sys_info_ && sys_info_.memory_total_kb > 0U &&
        sys_info_.memory_total_kb >= sys_info_.memory_available_kb) {
        const std::uint64_t used_kb = sys_info_.memory_total_kb - sys_info_.memory_available_kb;
        mem_pct = std::clamp(100.0 * static_cast<double>(used_kb) /
                                 static_cast<double>(sys_info_.memory_total_kb),
                             0.0, 100.0);
    }
    proto::shell::PanelControl mem_bar;
    mem_bar.control_id = "memory";
    mem_bar.kind = proto::shell::ControlKind::MetricBar;
    mem_bar.icon = "memory";
    mem_bar.title = "Memory";
    mem_bar.value_text =
        has_sys_info_ ? FormatMemoryUsage(sys_info_.memory_available_kb, sys_info_.memory_total_kb)
                      : "—";
    mem_bar.min_value = 0.0;
    mem_bar.max_value = 100.0;
    mem_bar.number_value = mem_pct;
    mem_bar.tone = proto::shell::Tone::Accent;
    panel.controls.push_back(std::move(mem_bar));

    proto::shell::PanelControl load_row;
    load_row.control_id = "load";
    load_row.kind = proto::shell::ControlKind::InfoRow;
    load_row.icon = "activity";
    load_row.title = "Load Average";
    load_row.value_text = has_sys_telemetry_
                              ? FormatLoad(sys_telemetry_.load_avg_1m, sys_telemetry_.load_avg_5m)
                              : "—";
    panel.controls.push_back(std::move(load_row));

    if (has_sys_telemetry_ &&
        (sys_telemetry_.under_voltage_now || sys_telemetry_.under_voltage_occurred)) {
        proto::shell::PanelControl uv_row;
        uv_row.control_id = "under_voltage";
        uv_row.kind = proto::shell::ControlKind::InfoRow;
        uv_row.icon = "warning";
        uv_row.title = "Power Rail";
        uv_row.value_text =
            sys_telemetry_.under_voltage_now ? "Under-voltage NOW" : "Under-voltage seen";
        uv_row.tone = sys_telemetry_.under_voltage_now ? proto::shell::Tone::Danger
                                                       : proto::shell::Tone::Warning;
        panel.controls.push_back(std::move(uv_row));
    }

    SendShellPanel(panel);
}

void PluginDaemon::SendShellRegister(const proto::shell::ShellItem &item)
{
    if (!client_.Connected()) {
        return;
    }
    const auto bytes = proto::EncodeDto(proto::shell::RegisterItem{item});
    (void)client_.SendCall(proto::shell::kServiceId,
                           static_cast<std::uint32_t>(proto::shell::Method::RegisterItem), bytes,
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::SendShellUpdate(const proto::shell::ShellItem &item)
{
    if (!client_.Connected()) {
        return;
    }
    const auto bytes = proto::EncodeDto(proto::shell::UpdateItem{item});
    (void)client_.SendCall(proto::shell::kServiceId,
                           static_cast<std::uint32_t>(proto::shell::Method::UpdateItem), bytes,
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::SendShellPanel(const proto::shell::ShellPanel &panel)
{
    if (!client_.Connected()) {
        return;
    }
    const auto bytes = proto::EncodeDto(proto::shell::UpdatePanel{panel});
    (void)client_.SendCall(proto::shell::kServiceId,
                           static_cast<std::uint32_t>(proto::shell::Method::UpdatePanel), bytes,
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

int PluginDaemon::Run()
{
    running_.store(true);
    std::uint64_t last_fast_ms = 0;
    std::uint64_t last_slow_ms = 0;

    while (running_.load()) {
        if (!client_.Connected()) {
            if (!ConnectAndRegister()) {
                ::usleep(200000);
                continue;
            }
            const std::uint64_t now = NowMonotonicMs();
            last_fast_ms = now;
            last_slow_ms = now;
        }

        pollfd pfd{};
        pfd.fd = client_.Fd();
        pfd.events = static_cast<short>(POLLIN | (client_.HasPendingWrite() ? POLLOUT : 0));
        const int ready = ::poll(&pfd, 1, 500);
        if (ready < 0 && errno != EINTR) {
            break;
        }

        if (client_.Connected() && !client_.Pump(0)) {
            client_.Disconnect();
            continue;
        }

        const std::uint64_t now = NowMonotonicMs();
        if (now >= last_fast_ms + 1000U) {
            last_fast_ms = now;
            RefreshClock(false);
            RefreshAiPresence(false);
        }
        if (now >= last_slow_ms + 5000U) {
            last_slow_ms = now;
            RefreshSystemStatus(false);
        }
    }

    client_.Disconnect();
    return 0;
}

} // namespace prism::shell_plugins
