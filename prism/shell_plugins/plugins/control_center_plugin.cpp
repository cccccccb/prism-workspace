#include "plugins/control_center_plugin.hpp"

#include "wm_status_client.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace prism::shell_plugins {

namespace {
constexpr std::string_view kControlItemId = "system.control";
constexpr std::string_view kSchemeSettingKey = "system.theme.color_scheme";

std::string FormatPct(int pct)
{
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%d%%", std::clamp(pct, 0, 100));
    return std::string(buf);
}

std::string NextColorScheme(std::string_view current)
{
    if (current == "light") {
        return "high-contrast-dark";
    }
    if (current == "high-contrast-dark") {
        return "dark";
    }
    return "light";
}

std::string ParseJsonString(std::string_view json_text, std::string_view fallback)
{
    const auto parsed = nlohmann::json::parse(json_text, nullptr, false);
    return (!parsed.is_discarded() && parsed.is_string()) ? parsed.get<std::string>()
                                                          : std::string(fallback);
}
} // namespace

ControlCenterPlugin::ControlCenterPlugin(VolumePlugin &volume, NetworkPlugin &network,
                                         InputDndPlugin &input_dnd)
    : volume_(volume), network_(network), input_dnd_(input_dnd)
{
}

void ControlCenterPlugin::OnConnect(IPluginHost &host)
{
    brightness_ = ProbeBrightness();
    const auto wm = QueryWmStatus();
    color_scheme_ = wm.color_scheme.empty() ? "dark" : wm.color_scheme;

    proto::shell::ShellItem control;
    control.item_id = std::string(kControlItemId);
    control.slot = proto::shell::Slot::DockRight;
    control.order = 100;
    control.kind = proto::shell::ItemKind::IconOnly;
    control.icon = "sliders";
    control.tooltip = "Control Center";
    control.visible = false;
    control.has_panel = true;
    control.panel_title = "Control Center";
    control.panel_width = 292U;
    host.RegisterShellItem(control);

    PublishPanel(host);
}

void ControlCenterPlugin::OnSettingChanged(IPluginHost &host, std::string_view key,
                                           std::string_view value_json)
{
    if (key != kSchemeSettingKey) {
        return;
    }
    const std::string next = ParseJsonString(value_json, color_scheme_);
    if (!next.empty() && next != color_scheme_) {
        color_scheme_ = next;
        PublishPanel(host);
    }
}

void ControlCenterPlugin::OnSignal(IPluginHost &host, PluginSignal signal)
{
    if (signal == PluginSignal::ControlSurfaceChanged) {
        PublishPanel(host);
    }
}

bool ControlCenterPlugin::OnAction(IPluginHost &host, const proto::shell::ActionEvent &ev)
{
    if (ev.item_id != kControlItemId) {
        return false;
    }

    if (ev.action == "opened") {
        network_.RefreshAll(host);
        brightness_ = ProbeBrightness();
        const auto wm = QueryWmStatus();
        if (!wm.color_scheme.empty()) {
            color_scheme_ = wm.color_scheme;
        }
        PublishPanel(host);
        return true;
    }

    if ((ev.action == "header_action" || ev.action == "footer_action") &&
        ev.control_id == "open_settings") {
        host.LaunchInstalledApp("demo_settings");
        return true;
    }

    if (ev.action == "page") {
        if (ev.value == "prev") {
            page_ = (page_ == 0U) ? 1U : (page_ - 1U);
        } else if (ev.value == "next") {
            page_ = (page_ + 1U) % 2U;
        } else if (!ev.value.empty() && ev.value[0] >= '0' && ev.value[0] <= '9') {
            page_ = static_cast<std::uint32_t>(ev.value[0] - '0') % 2U;
        }
        PublishPanel(host);
        return true;
    }

    if (ev.action == "click") {
        if (ev.control_id == "ctl_volume") {
            volume_.ToggleMute(host);
            return true;
        }
        return true;
    }

    if (ev.action == "option") {
        if (ev.value == "dnd") {
            input_dnd_.ToggleDnd(host);
        } else if (ev.value == "input_layout") {
            input_dnd_.ToggleInputLayout(host);
        } else if (ev.value == "appearance") {
            color_scheme_ = NextColorScheme(color_scheme_);
            host.WriteSystemSetting(kSchemeSettingKey, nlohmann::json(color_scheme_).dump());
            PublishPanel(host);
        } else if (ev.value == "high_contrast") {
            color_scheme_ = (color_scheme_ == "high-contrast-dark") ? "dark" : "high-contrast-dark";
            host.WriteSystemSetting(kSchemeSettingKey, nlohmann::json(color_scheme_).dump());
            PublishPanel(host);
        } else if (ev.value == "mute_toggle") {
            volume_.ToggleMute(host);
        } else if (ev.value == "open_network_settings") {
            host.LaunchInstalledApp("demo_settings");
        } else if (ev.value == "wifi" || ev.value == "bluetooth") {
            network_.RefreshAll(host);
            PublishPanel(host);
        }
        return true;
    }

    if (ev.action == "slider" && !ev.value.empty()) {
        const double val = std::clamp(std::strtod(ev.value.c_str(), nullptr), 0.0, 100.0);
        if (ev.control_id == "ctl_volume") {
            volume_.SetVolume(host, val, val < 0.5);
        } else if (ev.control_id == "ctl_brightness") {
            brightness_.percent = static_cast<int>(std::lround(val));
            if (brightness_.available) {
                (void)SetBrightnessPct(brightness_.percent);
            }
            PublishPanel(host);
        }
        return true;
    }

    return true;
}

void ControlCenterPlugin::PublishPanel(IPluginHost &host) const
{
    proto::shell::ShellPanel panel;
    panel.item_id = std::string(kControlItemId);
    panel.width = 292U;
    panel.footer_action_id = "open_settings";
    panel.footer_action_icon = "settings";
    panel.footer_action_tooltip = "Settings";
    panel.page_index = page_ % 2U;
    panel.page_count = 2U;

    const std::string scheme = color_scheme_.empty() ? "dark" : color_scheme_;

    if (panel.page_index == 0U) {
        panel.controls.push_back(network_.BuildToggleGridRow());

        proto::shell::PanelControl row2;
        row2.control_id = "ctl_theme_dnd";
        row2.kind = proto::shell::ControlKind::ToggleGrid;

        proto::shell::PanelOption theme_opt;
        theme_opt.id = "appearance";
        theme_opt.icon = scheme == "light" ? "sun" : "brush";
        theme_opt.label = "Theme";
        theme_opt.value =
            (scheme == "light") ? "Light" : (scheme == "high-contrast-dark" ? "Contrast" : "Dark");
        theme_opt.selected = (scheme != "light");
        row2.options.push_back(std::move(theme_opt));

        proto::shell::PanelOption dnd_opt;
        dnd_opt.id = "dnd";
        dnd_opt.icon = input_dnd_.DndEnabled() ? "bell-off" : "moon";
        dnd_opt.label = "Focus";
        dnd_opt.value = input_dnd_.DndEnabled() ? "On" : "Off";
        dnd_opt.selected = input_dnd_.DndEnabled();
        row2.options.push_back(std::move(dnd_opt));
        panel.controls.push_back(std::move(row2));

        panel.controls.push_back(volume_.BuildSliderControl());

        proto::shell::PanelControl bright_slider;
        bright_slider.control_id = "ctl_brightness";
        bright_slider.kind = proto::shell::ControlKind::SliderRow;
        bright_slider.icon = "sun";
        bright_slider.title = "Brightness";
        bright_slider.value_text = brightness_.available ? FormatPct(brightness_.percent) : "";
        bright_slider.number_value = static_cast<double>(brightness_.percent);
        bright_slider.min_value = 5.0;
        bright_slider.max_value = 100.0;
        bright_slider.tone = proto::shell::Tone::Warning;
        panel.controls.push_back(std::move(bright_slider));
    } else {
        // Page 2: Consistent 2x2 grid — Input/Contrast + Audio Progress Tile / Network Settings
        // Entry
        proto::shell::PanelControl row1;
        row1.control_id = "ctl_input_hc";
        row1.kind = proto::shell::ControlKind::ToggleGrid;

        proto::shell::PanelOption input_opt;
        input_opt.id = "input_layout";
        input_opt.icon = "keyboard";
        input_opt.label = "Input";
        input_opt.value = input_dnd_.InputLayout();
        input_opt.selected = (input_dnd_.InputLayout() != "EN");
        row1.options.push_back(std::move(input_opt));

        proto::shell::PanelOption hc_opt;
        hc_opt.id = "high_contrast";
        hc_opt.icon = "brush";
        hc_opt.label = "Contrast";
        hc_opt.value = (scheme == "high-contrast-dark") ? "High" : "Std";
        hc_opt.selected = (scheme == "high-contrast-dark");
        row1.options.push_back(std::move(hc_opt));
        panel.controls.push_back(std::move(row1));

        proto::shell::PanelControl row2;
        row2.control_id = "ctl_audio_net";
        row2.kind = proto::shell::ControlKind::ToggleGrid;
        row2.options.push_back(volume_.BuildGridProgressOption());
        row2.options.push_back(network_.BuildNetworkNavOption());
        panel.controls.push_back(std::move(row2));
    }

    host.UpdateShellPanel(panel);
}

} // namespace prism::shell_plugins
