#include "plugins/volume_plugin.hpp"

#include "prism/protocols/audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace prism::shell_plugins {

namespace {
constexpr std::string_view kVolumeItemId = "dock.volume";
constexpr std::string_view kControlPanelTarget = "system.control";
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
    audio_get_req_id_ = host.CallService(proto::audio::kServiceId,
                                         static_cast<std::uint32_t>(proto::audio::Method::GetState),
                                         proto::EncodeDto(proto::audio::GetState{}));
}

bool VolumePlugin::OnServiceReply(IPluginHost &host, const svc::Frame &frame)
{
    if (audio_get_req_id_ == 0U || frame.header.req_id != audio_get_req_id_) {
        return false;
    }
    audio_get_req_id_ = 0U;
    proto::audio::State state;
    if (proto::DecodeDto(frame.payload, state)) {
        volume_pct_ = std::clamp(state.volume * 100.0, 0.0, 100.0);
        muted_ = state.muted;
        PublishItem(host, false);
        host.NotifyControlCenterChanged();
    }
    return true;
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
    host.NotifyControlCenterChanged();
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
