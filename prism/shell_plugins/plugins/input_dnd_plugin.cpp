#include "plugins/input_dnd_plugin.hpp"

#include "prism/contracts/shortcut_keys.hpp"
#include "prism/protocols/settings.hpp"

#include <nlohmann/json.hpp>

namespace prism::shell_plugins {

namespace {
constexpr std::string_view kInputItemId = "dock.input";
constexpr std::string_view kDndItemId = "dock.dnd";
constexpr std::string_view kControlPanelTarget = "system.control";
constexpr std::string_view kInputSettingKey = "system.input.layout";
constexpr std::string_view kDndSettingKey = "system.notify.dnd";
constexpr std::string_view kShortcutDndToggle = "shell.dnd.toggle";

bool ParseJsonBool(std::string_view json_text, bool fallback)
{
    const auto parsed = nlohmann::json::parse(json_text, nullptr, false);
    return (!parsed.is_discarded() && parsed.is_boolean()) ? parsed.get<bool>() : fallback;
}

std::string ParseJsonString(std::string_view json_text, std::string_view fallback)
{
    const auto parsed = nlohmann::json::parse(json_text, nullptr, false);
    return (!parsed.is_discarded() && parsed.is_string()) ? parsed.get<std::string>()
                                                          : std::string(fallback);
}
} // namespace

void InputDndPlugin::OnConnect(IPluginHost &host)
{
    dnd_get_req_id_ = 0;
    input_get_req_id_ = 0;
    PublishItems(host, true);

    proto::shortcuts::ShortcutSpec dnd_shortcut{};
    dnd_shortcut.shortcut_id = std::string(kShortcutDndToggle);
    dnd_shortcut.title = "Toggle Do Not Disturb";
    dnd_shortcut.category = "System";
    dnd_shortcut.default_combo.modifiers =
        contracts::kShortcutModSuper | contracts::kShortcutModShift;
    dnd_shortcut.default_combo.keysym = contracts::kKeyD;
    dnd_shortcut.scope = proto::shortcuts::ShortcutScope::SystemShell;
    host.RegisterShortcut(dnd_shortcut);

    proto::settings::Get dnd_req;
    dnd_req.key = std::string(kDndSettingKey);
    dnd_get_req_id_ = host.CallService(proto::settings::kServiceId,
                                       static_cast<std::uint32_t>(proto::settings::Method::Get),
                                       proto::EncodeDto(dnd_req));

    proto::settings::Get input_req;
    input_req.key = std::string(kInputSettingKey);
    input_get_req_id_ = host.CallService(proto::settings::kServiceId,
                                         static_cast<std::uint32_t>(proto::settings::Method::Get),
                                         proto::EncodeDto(input_req));
}

bool InputDndPlugin::OnServiceReply(IPluginHost &host, const svc::Frame &frame)
{
    if (dnd_get_req_id_ != 0U && frame.header.req_id == dnd_get_req_id_) {
        dnd_get_req_id_ = 0U;
        proto::settings::GetReply reply;
        if (proto::DecodeDto(frame.payload, reply) && reply.found) {
            OnSettingChanged(host, kDndSettingKey, reply.entry.value_json);
        }
        return true;
    }
    if (input_get_req_id_ != 0U && frame.header.req_id == input_get_req_id_) {
        input_get_req_id_ = 0U;
        proto::settings::GetReply reply;
        if (proto::DecodeDto(frame.payload, reply) && reply.found) {
            OnSettingChanged(host, kInputSettingKey, reply.entry.value_json);
        }
        return true;
    }
    return false;
}

void InputDndPlugin::OnSettingChanged(IPluginHost &host, std::string_view key,
                                      std::string_view value_json)
{
    bool changed = false;
    if (key == kDndSettingKey) {
        const bool next = ParseJsonBool(value_json, dnd_enabled_);
        if (next != dnd_enabled_) {
            dnd_enabled_ = next;
            changed = true;
        }
    } else if (key == kInputSettingKey) {
        const std::string next = ParseJsonString(value_json, input_layout_);
        if (!next.empty() && next != input_layout_) {
            input_layout_ = next;
            changed = true;
        }
    }

    if (changed) {
        PublishItems(host, false);
        host.EmitSignal(PluginSignal::ControlSurfaceChanged);
    }
}

bool InputDndPlugin::OnShortcut(IPluginHost &host, const proto::shortcuts::TriggeredEvent &ev)
{
    if (ev.shortcut_id == kShortcutDndToggle) {
        ToggleDnd(host);
        return true;
    }
    return false;
}

bool InputDndPlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id == kInputItemId) {
        ToggleInputLayout(host);
        return true;
    }
    if (ev.item_id == kDndItemId) {
        ToggleDnd(host);
        return true;
    }
    return false;
}

void InputDndPlugin::ToggleInputLayout(IPluginHost &host)
{
    input_layout_ = (input_layout_ == "EN") ? "ZH" : "EN";
    host.WriteSystemSetting(kInputSettingKey, nlohmann::json(input_layout_).dump());
    PublishItems(host, false);
    host.EmitSignal(PluginSignal::ControlSurfaceChanged);
}

void InputDndPlugin::ToggleDnd(IPluginHost &host)
{
    dnd_enabled_ = !dnd_enabled_;
    host.WriteSystemSetting(kDndSettingKey, dnd_enabled_ ? "true" : "false");
    PublishItems(host, false);
    host.EmitSignal(PluginSignal::ControlSurfaceChanged);
}

void InputDndPlugin::PublishItems(IPluginHost &host, bool register_items) const
{
    auto send = [&](const proto::shell::ShellItem &item) {
        if (register_items) {
            host.RegisterShellItem(item);
        } else {
            host.UpdateShellItem(item);
        }
    };

    proto::shell::ShellItem input;
    input.item_id = std::string(kInputItemId);
    input.slot = proto::shell::Slot::DockRight;
    input.order = 20;
    input.kind = proto::shell::ItemKind::ToggleIcon;
    input.icon = "keyboard";
    input.tooltip = "Input · " + input_layout_;
    input.tone = input_layout_ == "EN" ? proto::shell::Tone::Normal : proto::shell::Tone::Accent;
    input.active = (input_layout_ != "EN");
    input.visible = true;
    input.has_panel = true;
    input.panel_target_id = std::string(kControlPanelTarget);
    input.panel_width = 292U;
    send(input);

    proto::shell::ShellItem dnd;
    dnd.item_id = std::string(kDndItemId);
    dnd.slot = proto::shell::Slot::DockRight;
    dnd.order = 40;
    dnd.kind = proto::shell::ItemKind::ToggleIcon;
    dnd.icon = "moon";
    dnd.tooltip = dnd_enabled_ ? "Focus · On" : "Focus · Off";
    dnd.tone = dnd_enabled_ ? proto::shell::Tone::Accent : proto::shell::Tone::Normal;
    dnd.active = dnd_enabled_;
    dnd.visible = true;
    dnd.has_panel = true;
    dnd.panel_target_id = std::string(kControlPanelTarget);
    dnd.panel_width = 292U;
    send(dnd);
}

} // namespace prism::shell_plugins
