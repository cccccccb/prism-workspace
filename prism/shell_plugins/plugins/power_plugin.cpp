#include "plugins/power_plugin.hpp"

#include "system_probes.hpp"

namespace prism::shell_plugins {

namespace {
constexpr std::string_view kPowerItemId = "system.power";
} // namespace

void PowerPlugin::OnConnect(IPluginHost &host)
{
    pending_confirm_.clear();

    proto::shell::ShellItem power;
    power.item_id = std::string(kPowerItemId);
    power.slot = proto::shell::Slot::DockRight;
    power.order = 200;
    power.kind = proto::shell::ItemKind::IconOnly;
    power.icon = "power";
    power.tooltip = "Power";
    power.tone = proto::shell::Tone::Danger;
    power.standalone = true;
    power.visible = true;
    power.has_panel = true;
    power.panel_title = "Power";
    power.panel_width = 216U;
    host.RegisterShellItem(power);

    PublishPanel(host);
}

bool PowerPlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id != kPowerItemId) {
        return false;
    }

    if (ev.action == "opened") {
        pending_confirm_.clear();
        PublishPanel(host);
        return true;
    }

    const std::string_view target =
        (ev.action == "option") ? std::string_view(ev.value) : std::string_view(ev.control_id);
    if (target == "reboot" || target == "poweroff") {
        pending_confirm_ = std::string(target);
        PublishPanel(host);
        return true;
    }

    if (target == "lock" || target == "logout" || target == "suspend") {
        pending_confirm_.clear();
        (void)RunSessionPowerAction(target);
        PublishPanel(host);
        return true;
    }

    if (target == "cancel_confirm") {
        pending_confirm_.clear();
        PublishPanel(host);
        return true;
    }

    if (target == "confirm_reboot" || target == "confirm_poweroff") {
        const std::string_view cmd = (target == "confirm_reboot") ? "reboot" : "poweroff";
        pending_confirm_.clear();
        (void)RunSessionPowerAction(cmd);
        PublishPanel(host);
        return true;
    }

    return true;
}

void PowerPlugin::PublishPanel(IPluginHost &host) const
{
    proto::shell::ShellPanel panel;
    panel.item_id = std::string(kPowerItemId);
    panel.width = 216U;

    if (!pending_confirm_.empty()) {
        const bool is_reboot = (pending_confirm_ == "reboot");
        proto::shell::PanelControl card;
        card.control_id = pending_confirm_;
        card.kind = proto::shell::ControlKind::ConfirmCard;
        card.icon = is_reboot ? "refresh" : "power";
        card.title = is_reboot ? "Restart" : "Power Off";
        card.tone = is_reboot ? proto::shell::Tone::Warning : proto::shell::Tone::Danger;

        proto::shell::PanelOption cancel;
        cancel.id = "cancel_confirm";
        cancel.label = "Cancel";
        cancel.selected = false;
        card.options.push_back(std::move(cancel));

        proto::shell::PanelOption confirm;
        confirm.id = "confirm_" + pending_confirm_;
        confirm.label = is_reboot ? "Restart" : "Power Off";
        confirm.selected = true;
        card.options.push_back(std::move(confirm));

        panel.controls.push_back(std::move(card));
        host.UpdateShellPanel(panel);
        return;
    }

    proto::shell::PanelControl session_row;
    session_row.control_id = "power_session";
    session_row.kind = proto::shell::ControlKind::IconRow;

    proto::shell::PanelOption lock_opt;
    lock_opt.id = "lock";
    lock_opt.icon = "lock";
    lock_opt.label = "Lock";
    session_row.options.push_back(std::move(lock_opt));

    proto::shell::PanelOption logout_opt;
    logout_opt.id = "logout";
    logout_opt.icon = "logout";
    logout_opt.label = "Log Out";
    session_row.options.push_back(std::move(logout_opt));

    proto::shell::PanelOption sleep_opt;
    sleep_opt.id = "suspend";
    sleep_opt.icon = "moon";
    sleep_opt.label = "Sleep";
    session_row.options.push_back(std::move(sleep_opt));
    panel.controls.push_back(std::move(session_row));

    proto::shell::PanelControl sep;
    sep.control_id = "sep_power";
    sep.kind = proto::shell::ControlKind::Separator;
    panel.controls.push_back(std::move(sep));

    proto::shell::PanelControl critical_row;
    critical_row.control_id = "power_critical";
    critical_row.kind = proto::shell::ControlKind::IconRow;

    proto::shell::PanelOption reboot_opt;
    reboot_opt.id = "reboot";
    reboot_opt.icon = "refresh";
    reboot_opt.label = "Restart";
    reboot_opt.value = "warning";
    critical_row.options.push_back(std::move(reboot_opt));

    proto::shell::PanelOption off_opt;
    off_opt.id = "poweroff";
    off_opt.icon = "power";
    off_opt.label = "Power Off";
    off_opt.value = "danger";
    critical_row.options.push_back(std::move(off_opt));
    panel.controls.push_back(std::move(critical_row));

    host.UpdateShellPanel(panel);
}

} // namespace prism::shell_plugins
