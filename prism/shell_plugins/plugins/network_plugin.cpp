#include "plugins/network_plugin.hpp"

namespace prism::shell_plugins {

namespace {
constexpr std::string_view kBluetoothItemId = "dock.bluetooth";
constexpr std::string_view kControlPanelTarget = "system.control";
} // namespace

void NetworkPlugin::OnConnect(IPluginHost &host)
{
    net_ = ProbeNetwork();
    bt_ = ProbeBluetooth();
    PublishBluetoothItem(host, true);
}

bool NetworkPlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id != kBluetoothItemId) {
        return false;
    }
    bt_ = ProbeBluetooth();
    PublishBluetoothItem(host, false);
    host.EmitSignal(PluginSignal::ControlSurfaceChanged);
    return true;
}

void NetworkPlugin::RefreshAll(IPluginHost &host)
{
    net_ = ProbeNetwork();
    bt_ = ProbeBluetooth();
    PublishBluetoothItem(host, false);
}

void NetworkPlugin::PublishBluetoothItem(IPluginHost &host, bool register_item) const
{
    proto::shell::ShellItem item;
    item.item_id = std::string(kBluetoothItemId);
    item.slot = proto::shell::Slot::DockRight;
    item.order = 30;
    item.kind = proto::shell::ItemKind::ToggleIcon;
    item.icon = "bluetooth";
    item.tooltip =
        bt_.available ? (bt_.powered ? "Bluetooth · On" : "Bluetooth · Off") : "Bluetooth";
    item.tone = bt_.powered ? proto::shell::Tone::Accent : proto::shell::Tone::Normal;
    item.active = bt_.powered;
    item.visible = true;
    item.has_panel = true;
    item.panel_target_id = std::string(kControlPanelTarget);
    item.panel_width = 292U;

    if (register_item) {
        host.RegisterShellItem(item);
    } else {
        host.UpdateShellItem(item);
    }
}

proto::shell::PanelControl NetworkPlugin::BuildToggleGridRow() const
{
    proto::shell::PanelControl row;
    row.control_id = "ctl_net_bt";
    row.kind = proto::shell::ControlKind::ToggleGrid;

    proto::shell::PanelOption net_opt;
    net_opt.id = "wifi";
    net_opt.icon = net_.online ? "wifi" : "wifi-off";
    net_opt.label = net_.wireless ? "Wi-Fi" : "Network";
    net_opt.value =
        net_.online ? (net_.interface_name.empty() ? "On" : net_.interface_name) : "Off";
    net_opt.selected = net_.online;
    row.options.push_back(std::move(net_opt));

    proto::shell::PanelOption bt_opt;
    bt_opt.id = "bluetooth";
    bt_opt.icon = "bluetooth";
    bt_opt.label = "Bluetooth";
    bt_opt.value = bt_.available ? (bt_.powered ? "On" : "Off") : "None";
    bt_opt.selected = bt_.powered;
    row.options.push_back(std::move(bt_opt));
    return row;
}

proto::shell::PanelOption NetworkPlugin::BuildNetworkNavOption() const
{
    proto::shell::PanelOption opt;
    opt.id = "open_network_settings";
    opt.icon = net_.online ? "wifi" : "wifi-off";
    opt.label =
        net_.online ? (net_.interface_name.empty() ? "Network" : net_.interface_name) : "Offline";
    opt.value = net_.online ? (net_.wireless ? "Wi-Fi" : "LAN") : "—";
    opt.selected = net_.online;
    opt.has_chevron = true;
    return opt;
}

} // namespace prism::shell_plugins
