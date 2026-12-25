#include "plugins/volume_plugin.hpp"

#include "prism/contracts/shortcut_keys.hpp"
#include "prism/protocols/audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace prism::shell_plugins {

namespace {
constexpr std::string_view kVolumeItemId = "dock.volume";
constexpr std::string_view kControlPanelTarget = "system.control";
constexpr std::string_view kShortcutVolUp = "shell.audio.volume_up";
constexpr std::string_view kShortcutVolDown = "shell.audio.volume_down";
constexpr std::string_view kShortcutMute = "shell.audio.mute";
constexpr double kVolumeStepPct = 5.0;

proto::shortcuts::ShortcutSpec MakeMediaShortcut(std::string_view id, std::string_view title,
                                                 std::uint32_t keysym,
                                                 proto::shortcuts::TriggerMode trigger)
{
    proto::shortcuts::ShortcutSpec spec{};
    spec.shortcut_id.assign(id);
    spec.title.assign(title);
    spec.category = "Media";
    spec.default_combo.keysym = keysym;
    spec.default_combo.trigger = trigger;
    spec.scope = proto::shortcuts::ShortcutScope::SystemShell;
    spec.allow_on_lockscreen = true;
    return spec;
}
} // namespace

std::string VolumePlugin::FormatPct(double pct)
{
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%d%%",
                  static_cast<int>(std::lround(std::clamp(pct, 0.0, 100.0))));
    return std::string(buf);
}

void VolumePlugin::OnConnect(IPluginHost &host)
{
    audio_get_req_id_ = 0;
    PublishItem(host, true);
    host.RegisterShortcut(MakeMediaShortcut(kShortcutVolUp, "Volume Up",
                                            contracts::kKeyAudioRaiseVolume,
                                            proto::shortcuts::TriggerMode::OnRepeat));
    host.RegisterShortcut(MakeMediaShortcut(kShortcutVolDown, "Volume Down",
                                            contracts::kKeyAudioLowerVolume,
                                            proto::shortcuts::TriggerMode::OnRepeat));
    host.RegisterShortcut(MakeMediaShortcut(kShortcutMute, "Toggle Mute", contracts::kKeyAudioMute,
                                            proto::shortcuts::TriggerMode::OnPress));
    audio_get_req_id_ = host.CallService(proto::audio::kServiceId,
                                         static_cast<std::uint32_t>(proto::audio::Method::GetState),
                                         proto::EncodeDto(proto::audio::GetState{}));
}

bool VolumePlugin::OnShortcut(IPluginHost &host, const proto::shortcuts::TriggeredEvent &ev)
{
    if (ev.shortcut_id == kShortcutVolUp) {
        SetVolume(host, volume_pct_ + kVolumeStepPct, false);
        return true;
    }
    if (ev.shortcut_id == kShortcutVolDown) {
        SetVolume(host, volume_pct_ - kVolumeStepPct, muted_);
        return true;
    }
    if (ev.shortcut_id == kShortcutMute) {
        ToggleMute(host);
        return true;
    }
    return false;
}

bool VolumePlugin::OnServiceReply(IPluginHost &host, const svc::Frame &frame)
{
    if (audio_get_req_id_ != 0U && frame.header.req_id == audio_get_req_id_) {
        audio_get_req_id_ = 0U;
        if (frame.header.status_code != static_cast<std::uint32_t>(svc::Status::Ok)) {
            return true;
        }
        proto::audio::State state;
        if (proto::DecodeDto(frame.payload, state)) {
            volume_pct_ = std::clamp(state.volume * 100.0, 0.0, 100.0);
            muted_ = state.muted;
            PublishItem(host, false);
            host.EmitSignal(PluginSignal::ControlSurfaceChanged);
        }
        return true;
    }
    if (frame.header.service_id == static_cast<std::uint32_t>(proto::audio::kServiceId) &&
        frame.header.status_code == static_cast<std::uint32_t>(svc::Status::NotFound)) {
        return true;
    }
    return false;
}

bool VolumePlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id != kVolumeItemId) {
        return false;
    }
    ToggleMute(host);
    return true;
}

void VolumePlugin::ToggleMute(IPluginHost &host)
{
    SetVolume(host, volume_pct_, !muted_);
}

void VolumePlugin::SetVolume(IPluginHost &host, double percent, bool muted)
{
    volume_pct_ = std::clamp(percent, 0.0, 100.0);
    muted_ = muted;

    proto::audio::SetVolume req;
    req.volume = volume_pct_ / 100.0;
    req.muted = muted_;
    (void)host.CallService(proto::audio::kServiceId,
                           static_cast<std::uint32_t>(proto::audio::Method::SetVolume),
                           proto::EncodeDto(req));

    PublishItem(host, false);
    host.EmitSignal(PluginSignal::ControlSurfaceChanged);
}

void VolumePlugin::PublishItem(IPluginHost &host, bool register_item) const
{
    proto::shell::ShellItem item;
    item.item_id = std::string(kVolumeItemId);
    item.slot = proto::shell::Slot::DockRight;
    item.order = 10;
    item.kind = proto::shell::ItemKind::ToggleIcon;
    item.icon = muted_ ? "volume-mute" : "volume";
    item.tooltip = muted_ ? "Audio · Muted" : ("Audio · " + FormatPct(volume_pct_));
    item.tone = muted_ ? proto::shell::Tone::Normal : proto::shell::Tone::Accent;
    item.active = !muted_;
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

proto::shell::PanelControl VolumePlugin::BuildSliderControl() const
{
    proto::shell::PanelControl slider;
    slider.control_id = "ctl_volume";
    slider.kind = proto::shell::ControlKind::SliderRow;
    slider.icon = muted_ ? "volume-mute" : "volume";
    slider.title = "Volume";
    slider.value_text = muted_ ? "0%" : FormatPct(volume_pct_);
    slider.number_value = muted_ ? 0.0 : volume_pct_;
    slider.min_value = 0.0;
    slider.max_value = 100.0;
    slider.tone = proto::shell::Tone::Accent;
    return slider;
}

proto::shell::PanelOption VolumePlugin::BuildGridProgressOption() const
{
    proto::shell::PanelOption opt;
    opt.id = "mute_toggle";
    opt.icon = muted_ ? "volume-mute" : "volume";
    opt.label = "Audio";
    opt.value = muted_ ? "0%" : FormatPct(volume_pct_);
    opt.selected = !muted_;
    opt.progress = muted_ ? 0.0 : std::clamp(volume_pct_ / 100.0, 0.0, 1.0);
    return opt;
}

} // namespace prism::shell_plugins
