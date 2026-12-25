#include "plugins/system_health_plugin.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace prism::shell_plugins {

namespace {

constexpr std::string_view kStatusItemId = "system.status";
constexpr std::uint64_t kPollIntervalMs = 5000U;

} // namespace

void SystemHealthPlugin::OnConnect(IPluginHost &host)
{
    sys_info_req_id_ = 0U;
    sys_telemetry_req_id_ = 0U;
    last_tick_ms_ = 0U;
    last_status_sig_.clear();

    net_status_ = ProbeNetwork();
    PublishItemAndPanel(host, true);
    RequestSystemQueries(host);
}

void SystemHealthPlugin::OnTick(IPluginHost &host, std::uint64_t now_ms)
{
    if (last_tick_ms_ == 0U || now_ms >= last_tick_ms_ + kPollIntervalMs) {
        last_tick_ms_ = now_ms;
        Refresh(host, false);
    }
}

bool SystemHealthPlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id != kStatusItemId) {
        return false;
    }
    if (ev.action == "opened") {
        net_status_ = ProbeNetwork();
        RequestSystemQueries(host);
        PublishItemAndPanel(host, false);
    }
    return true;
}

bool SystemHealthPlugin::OnServiceReply(IPluginHost &host, const svc::Frame &frame)
{
    if (sys_info_req_id_ != 0U && frame.header.req_id == sys_info_req_id_) {
        sys_info_req_id_ = 0U;
        if (frame.header.status_code == static_cast<std::uint32_t>(svc::Status::Ok) &&
            proto::DecodeDto(frame.payload, sys_info_)) {
            has_sys_info_ = true;
            PublishItemAndPanel(host, false);
        }
        return true;
    }

    if (sys_telemetry_req_id_ != 0U && frame.header.req_id == sys_telemetry_req_id_) {
        sys_telemetry_req_id_ = 0U;
        if (frame.header.status_code == static_cast<std::uint32_t>(svc::Status::Ok) &&
            proto::DecodeDto(frame.payload, sys_telemetry_)) {
            has_sys_telemetry_ = true;
            PublishItemAndPanel(host, false);
        }
        return true;
    }

    return false;
}

void SystemHealthPlugin::RequestSystemQueries(IPluginHost &host)
{
    sys_info_req_id_ = host.CallService(proto::system::kServiceId,
                                        static_cast<std::uint32_t>(proto::system::Method::GetInfo),
                                        proto::EncodeDto(proto::system::GetInfo{}));
    sys_telemetry_req_id_ = host.CallService(
        proto::system::kServiceId, static_cast<std::uint32_t>(proto::system::Method::GetTelemetry),
        proto::EncodeDto(proto::system::GetTelemetry{}));
}

void SystemHealthPlugin::Refresh(IPluginHost &host, bool force)
{
    net_status_ = ProbeNetwork();
    RequestSystemQueries(host);

    const std::string sig =
        std::string(net_status_.online ? "1" : "0") + "|" + net_status_.interface_name;
    if (force || sig != last_status_sig_) {
        last_status_sig_ = sig;
        PublishItemAndPanel(host, false);
    }
}

void SystemHealthPlugin::PublishItemAndPanel(IPluginHost &host, bool register_item) const
{
    using Severity = proto::system::HealthSeverity;
    const bool hot_danger =
        has_sys_telemetry_ && sys_telemetry_.thermal_health == Severity::Critical;
    const bool hot_warn = has_sys_telemetry_ && sys_telemetry_.thermal_health == Severity::Warning;
    const bool power_danger =
        has_sys_telemetry_ && sys_telemetry_.power_health == Severity::Critical;
    const bool power_warn = has_sys_telemetry_ && sys_telemetry_.power_health == Severity::Warning;
    const bool has_battery = has_sys_telemetry_ && sys_telemetry_.battery_present;
    const bool low_batt_danger =
        has_battery && !sys_telemetry_.battery_charging && sys_telemetry_.battery_percent <= 10U;
    const bool low_batt_warn =
        has_battery && !sys_telemetry_.battery_charging && sys_telemetry_.battery_percent <= 20U;

    proto::shell::Tone tone = proto::shell::Tone::Success;
    std::string alert_label;
    if (power_danger) {
        tone = proto::shell::Tone::Danger;
        alert_label = sys_telemetry_.under_voltage_now ? "Low Power" : "Power Fault";
    } else if (hot_danger) {
        tone = proto::shell::Tone::Danger;
        alert_label =
            sys_telemetry_.temp_available ? FormatTemp(sys_telemetry_.cpu_temp_c) : "Throttled";
    } else if (low_batt_danger) {
        tone = proto::shell::Tone::Danger;
        alert_label = std::to_string(sys_telemetry_.battery_percent) + "%";
    } else if (!net_status_.online) {
        tone = proto::shell::Tone::Warning;
        alert_label = "Offline";
    } else if (power_warn) {
        tone = proto::shell::Tone::Warning;
        alert_label = "Power Warn";
    } else if (hot_warn) {
        tone = proto::shell::Tone::Warning;
        alert_label =
            sys_telemetry_.temp_available ? FormatTemp(sys_telemetry_.cpu_temp_c) : "Throttled";
    } else if (low_batt_warn) {
        tone = proto::shell::Tone::Warning;
        alert_label = std::to_string(sys_telemetry_.battery_percent) + "%";
    }

    proto::shell::ShellItem item;
    item.item_id = std::string(kStatusItemId);
    item.slot = proto::shell::Slot::TopbarRight;
    item.order = 200;
    item.kind =
        alert_label.empty() ? proto::shell::ItemKind::IconOnly : proto::shell::ItemKind::StatusPill;
    item.icon = !net_status_.online ? "wifi-off" : (has_battery ? "battery" : "wifi");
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
        host.RegisterShellItem(item);
    } else {
        host.UpdateShellItem(item);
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
    tiles.options.push_back({"power", "Power",
                             has_battery ? (std::to_string(sys_telemetry_.battery_percent) +
                                            "% · " + sys_telemetry_.battery_status)
                                         : "AC Power",
                             has_battery ? "battery" : "power", false});
    panel.controls.push_back(std::move(tiles));

    proto::shell::PanelControl cpu_bar;
    cpu_bar.control_id = "thermal";
    cpu_bar.kind = proto::shell::ControlKind::MetricBar;
    cpu_bar.icon = "cpu";
    cpu_bar.title = "CPU Thermal";
    cpu_bar.value_text = (has_sys_telemetry_ && sys_telemetry_.temp_available)
                             ? FormatTemp(sys_telemetry_.cpu_temp_c)
                             : "N/A";
    const double temp_scale = (has_sys_telemetry_ && sys_telemetry_.temp_crit_c > 0.0)
                                  ? sys_telemetry_.temp_crit_c
                                  : 100.0;
    cpu_bar.min_value = 0.0;
    cpu_bar.max_value = temp_scale;
    cpu_bar.number_value = (has_sys_telemetry_ && sys_telemetry_.temp_available)
                               ? std::clamp(sys_telemetry_.cpu_temp_c, 0.0, temp_scale)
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

    if (power_danger || power_warn) {
        proto::shell::PanelControl uv_row;
        uv_row.control_id = "power_rail";
        uv_row.kind = proto::shell::ControlKind::InfoRow;
        uv_row.icon = "warning";
        uv_row.title = "Power Rail";
        uv_row.value_text = sys_telemetry_.under_voltage_now
                                ? "Under-voltage NOW"
                                : (sys_telemetry_.under_voltage_occurred
                                       ? "Under-voltage seen"
                                       : (power_danger ? "Power fault NOW" : "Power fault seen"));
        uv_row.tone = power_danger ? proto::shell::Tone::Danger : proto::shell::Tone::Warning;
        panel.controls.push_back(std::move(uv_row));
    }

    if (has_sys_telemetry_ &&
        (sys_telemetry_.thermal_throttled_now || sys_telemetry_.thermal_throttled_occurred)) {
        proto::shell::PanelControl th_row;
        th_row.control_id = "thermal_throttle";
        th_row.kind = proto::shell::ControlKind::InfoRow;
        th_row.icon = "cpu";
        th_row.title = "Thermal Limit";
        th_row.value_text =
            sys_telemetry_.thermal_throttled_now ? "Throttling NOW" : "Throttled earlier";
        th_row.tone = sys_telemetry_.thermal_throttled_now ? proto::shell::Tone::Danger
                                                           : proto::shell::Tone::Warning;
        panel.controls.push_back(std::move(th_row));
    }

    host.UpdateShellPanel(panel);
}

} // namespace prism::shell_plugins
