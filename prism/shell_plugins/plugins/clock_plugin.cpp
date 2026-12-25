#include "plugins/clock_plugin.hpp"

#include "system_probes.hpp"

#include <string_view>
#include <utility>

namespace prism::shell_plugins {

namespace {

constexpr std::string_view kClockItemId = "system.clock";
constexpr std::uint64_t kClockIntervalMs = 1000U;
constexpr std::uint64_t kInfoIntervalMs = 30000U;

} // namespace

void ClockPlugin::OnConnect(IPluginHost &host)
{
    sys_info_req_id_ = 0U;
    last_clock_tick_ms_ = 0U;
    last_info_tick_ms_ = 0U;
    last_clock_label_.clear();
    last_clock_date_.clear();

    Refresh(host, true);
    RequestSystemInfo(host);
}

void ClockPlugin::OnTick(IPluginHost &host, std::uint64_t now_ms)
{
    if (last_clock_tick_ms_ == 0U || now_ms >= last_clock_tick_ms_ + kClockIntervalMs) {
        last_clock_tick_ms_ = now_ms;
        Refresh(host, false);
    }
    if (last_info_tick_ms_ == 0U || now_ms >= last_info_tick_ms_ + kInfoIntervalMs) {
        last_info_tick_ms_ = now_ms;
        RequestSystemInfo(host);
    }
}

bool ClockPlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id != kClockItemId) {
        return false;
    }
    if (ev.action == "opened") {
        RequestSystemInfo(host);
        PublishPanel(host);
    }
    return true;
}

bool ClockPlugin::OnServiceReply(IPluginHost &host, const svc::Frame &frame)
{
    if (sys_info_req_id_ == 0U || frame.header.req_id != sys_info_req_id_) {
        return false;
    }
    sys_info_req_id_ = 0U;
    if (frame.header.status_code != static_cast<std::uint32_t>(svc::Status::Ok)) {
        return true;
    }
    if (proto::DecodeDto(frame.payload, sys_info_)) {
        has_sys_info_ = true;
        PublishPanel(host);
    }
    return true;
}

void ClockPlugin::RequestSystemInfo(IPluginHost &host)
{
    sys_info_req_id_ = host.CallService(proto::system::kServiceId,
                                        static_cast<std::uint32_t>(proto::system::Method::GetInfo),
                                        proto::EncodeDto(proto::system::GetInfo{}));
}

void ClockPlugin::Refresh(IPluginHost &host, bool register_item)
{
    const std::string date_short = FormatLocalTime("%b %d");
    const std::string time_short = FormatLocalTime("%H:%M");
    const std::string label_sig = date_short + " " + time_short;
    const std::string full_date = FormatLocalTime("%A, %b %d, %Y");
    if (!register_item && label_sig == last_clock_label_ && full_date == last_clock_date_) {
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

    if (register_item) {
        host.RegisterShellItem(item);
    } else {
        host.UpdateShellItem(item);
    }
    PublishPanel(host);
}

void ClockPlugin::PublishPanel(IPluginHost &host) const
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
    if (has_sys_info_) {
        hdr.value_text = sys_info_.board_model.empty()
                             ? sys_info_.architecture
                             : (sys_info_.board_model + " · " + sys_info_.architecture);
    }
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

    host.UpdateShellPanel(panel);
}

} // namespace prism::shell_plugins
