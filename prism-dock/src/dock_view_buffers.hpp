#pragma once

#include "dock_contract.hpp"
#include "dock_models.hpp"

#include "prism/app/app_visuals.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace prism::dock {

struct OwnedAppEntry {
    std::string app_id;
    std::string name;
    std::string icon;
    std::uint8_t accent_kind{0};
    bool running{false};
    bool pinned{false};
    bool launching{false};

    DockAppEntry AsView() const noexcept
    {
        DockAppEntry out{};
        out.app_id = app_id;
        out.name = name;
        out.icon = icon;
        out.accent_kind = static_cast<double>(accent_kind);
        out.running = running;
        out.pinned = pinned;
        out.launching = launching;
        return out;
    }
};

struct OwnedMatrixCell {
    std::string item_id;
    std::string icon;
    std::string label;
    std::string tooltip;
    double tone{0.0};
    bool active{false};
    bool has_panel{false};
    bool has_attention{false};

    DockMatrixCell AsView() const noexcept
    {
        DockMatrixCell out{};
        out.item_id = item_id;
        out.icon = icon;
        out.has_icon = !icon.empty();
        out.label = label;
        out.tooltip = tooltip;
        out.tone = tone;
        out.active = active;
        out.has_panel = has_panel;
        out.has_attention = has_attention;
        return out;
    }
};

struct OwnedPageDot {
    std::string page_key;
    bool active{false};

    PanelPageDot AsView() const noexcept
    {
        PanelPageDot out{};
        out.page_key = page_key;
        out.active = active;
        return out;
    }
};

struct OwnedPluginItem {
    std::string item_id;
    std::string icon;
    std::string label;
    std::string tooltip;
    double tone{0.0};
    bool active{false};
    bool has_panel{false};
    bool show_divider{false};

    DockPluginItem AsView() const noexcept
    {
        DockPluginItem out{};
        out.item_id = item_id;
        out.icon = icon;
        out.has_icon = !icon.empty();
        out.label = label;
        out.has_label = !label.empty();
        out.tooltip = tooltip;
        out.tone = tone;
        out.active = active;
        out.has_panel = has_panel;
        out.show_divider = show_divider;
        return out;
    }
};

struct OwnedPanelRow {
    std::string control_id;
    double kind{0.0};
    std::string icon_name;
    std::string title;
    std::string subtitle;
    std::string value_text;
    bool checked{false};
    double number_value{0.0};
    double min_value{0.0};
    double max_value{100.0};
    double progress_ratio{0.0};
    double tone{0.0};
    bool has_opt0{false};
    std::string opt0_id;
    std::string opt0_label;
    std::string opt0_value;
    std::string opt0_icon;
    bool opt0_selected{false};
    bool opt0_has_progress{false};
    double opt0_progress{0.0};
    bool opt0_has_chevron{false};
    bool has_opt1{false};
    std::string opt1_id;
    std::string opt1_label;
    std::string opt1_value;
    std::string opt1_icon;
    bool opt1_selected{false};
    bool opt1_has_progress{false};
    double opt1_progress{0.0};
    bool opt1_has_chevron{false};
    bool has_opt2{false};
    std::string opt2_id;
    std::string opt2_label;
    std::string opt2_value;
    std::string opt2_icon;
    bool opt2_selected{false};

    DockPanelRow AsView() const noexcept
    {
        DockPanelRow out{};
        out.control_id = control_id;
        out.kind = kind;
        out.icon_name = icon_name;
        out.has_icon = !icon_name.empty();
        out.title = title;
        out.subtitle = subtitle;
        out.has_subtitle = !subtitle.empty();
        out.value_text = value_text;
        out.has_value = !value_text.empty();
        out.checked = checked;
        out.number_value = number_value;
        out.min_value = min_value;
        out.max_value = max_value;
        out.progress_ratio = progress_ratio;
        out.tone = tone;
        out.has_opt0 = has_opt0;
        out.opt0_id = opt0_id;
        out.opt0_label = opt0_label;
        out.opt0_value = opt0_value;
        out.opt0_icon = opt0_icon;
        out.opt0_selected = opt0_selected;
        out.opt0_has_progress = opt0_has_progress;
        out.opt0_progress = opt0_progress;
        out.opt0_has_chevron = opt0_has_chevron;
        out.has_opt1 = has_opt1;
        out.opt1_id = opt1_id;
        out.opt1_label = opt1_label;
        out.opt1_value = opt1_value;
        out.opt1_icon = opt1_icon;
        out.opt1_selected = opt1_selected;
        out.opt1_has_progress = opt1_has_progress;
        out.opt1_progress = opt1_progress;
        out.opt1_has_chevron = opt1_has_chevron;
        out.has_opt2 = has_opt2;
        out.opt2_id = opt2_id;
        out.opt2_label = opt2_label;
        out.opt2_value = opt2_value;
        out.opt2_icon = opt2_icon;
        out.opt2_selected = opt2_selected;
        return out;
    }
};

struct OwnedActiveAppEntry {
    std::uint64_t node_id{0};
    std::string app_id;
    std::string name;
    std::string icon;
    std::string anchor_key;
    std::uint8_t accent_kind{0};
    bool focused{false};
    bool minimized{false};

    DockActiveAppEntry AsView() const noexcept
    {
        DockActiveAppEntry out{};
        out.node_id = static_cast<double>(node_id);
        out.app_id = app_id;
        out.name = name;
        out.icon = icon;
        out.anchor_key = anchor_key;
        out.accent_kind = static_cast<double>(accent_kind);
        out.focused = focused;
        out.minimized = minimized;
        return out;
    }
};

struct OwnedDockPresetSlot {
    double idx{0.0};
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};
    std::string icon;
    bool has_icon{false};
    double icon_size{0.0};
    double accent_kind{0.0};
};

struct OwnedPresetEntry {
    std::string id;
    std::string name;
    std::string icon;
    bool pinned{false};
    bool ai_recommended{false};
    bool is_open{false};
    bool is_active{false};
    double sort_order{0.0};
    std::vector<OwnedDockPresetSlot> owned_slots;
    mutable std::vector<DockPresetSlot> slots_view;

    DockPresetEntry AsView() const
    {
        slots_view.clear();
        slots_view.reserve(owned_slots.size());
        for (const auto &s : owned_slots) {
            DockPresetSlot v{};
            v.idx = s.idx;
            v.x = s.x;
            v.y = s.y;
            v.w = s.w;
            v.h = s.h;
            v.icon = s.icon;
            v.has_icon = s.has_icon;
            v.icon_size = s.icon_size;
            v.accent_kind = s.accent_kind;
            slots_view.push_back(v);
        }
        DockPresetEntry out{};
        out.id = id;
        out.name = name;
        out.icon = icon;
        out.pinned = pinned;
        out.ai_recommended = ai_recommended;
        out.is_open = is_open;
        out.is_active = is_active;
        out.sort_order = sort_order;
        out.slots = slots_view;
        return out;
    }
};

inline OwnedPresetEntry MakeOwnedPreset(const proto::presets::WorkspacePreset &preset,
                                        const DockCatalogModel &catalog, bool is_open,
                                        bool is_active, std::size_t index)
{
    constexpr double kPadX = 3.0;
    constexpr double kPadY = 3.0;
    constexpr double kInnerW = 42.0;
    constexpr double kInnerH = 24.0;
    constexpr double kGap = 2.0;

    OwnedPresetEntry out;
    out.id = preset.id;
    out.name = preset.name.empty() ? preset.id : preset.name;
    out.icon = preset.icon.empty() ? "layout-bsp" : preset.icon;
    out.pinned = preset.pinned;
    out.ai_recommended = preset.ai_recommended;
    out.is_open = is_open;
    out.is_active = is_active;
    out.sort_order = preset.pinned ? static_cast<double>(preset.pin_order)
                                   : (10000.0 + static_cast<double>(index));
    out.owned_slots.reserve(preset.slots.size());
    for (std::size_t i = 0; i < preset.slots.size(); ++i) {
        const auto &src = preset.slots[i];
        OwnedDockPresetSlot slot{};
        slot.idx = static_cast<double>(i);
        slot.x = std::round(kPadX + src.x * kInnerW + kGap * 0.5);
        slot.y = std::round(kPadY + src.y * kInnerH + kGap * 0.5);
        slot.w = std::max(4.0, std::round(src.w * kInnerW - kGap));
        slot.h = std::max(4.0, std::round(src.h * kInnerH - kGap));
        const auto resolved = catalog.ResolveOne(src.app_id);
        const auto icon_spec =
            prism::app::ComputeSlotIconSpec(slot.w, slot.h, 0.56, 7.0, 12.0, 9.0);
        slot.icon = resolved.icon;
        slot.has_icon = icon_spec.visible && !slot.icon.empty();
        slot.icon_size = icon_spec.icon_size;
        slot.accent_kind = static_cast<double>(resolved.accent_kind);
        out.owned_slots.push_back(std::move(slot));
    }
    return out;
}

inline OwnedAppEntry MakeOwnedApp(const ResolvedAppInfo &info)
{
    return {info.app_id,  info.name,   info.icon,     info.accent_kind,
            info.running, info.pinned, info.launching};
}

inline OwnedMatrixCell MakeOwnedMatrixCell(const proto::shell::ShellItem &item)
{
    OwnedMatrixCell out;
    out.item_id = item.item_id;
    out.icon = item.icon;
    out.label = item.label;
    out.tooltip = item.tooltip.empty() ? item.item_id : item.tooltip;
    out.tone = static_cast<double>(static_cast<std::uint8_t>(item.tone));
    out.active = item.active;
    out.has_panel = item.has_panel;
    out.has_attention = item.attention || item.badge_count > 0U;
    return out;
}

inline OwnedPluginItem MakeOwnedPlugin(const proto::shell::ShellItem &item, bool show_divider)
{
    OwnedPluginItem out;
    out.item_id = item.item_id;
    out.icon = item.icon;
    out.label = item.label;
    out.tooltip = item.tooltip.empty() ? item.panel_title : item.tooltip;
    out.tone = static_cast<double>(static_cast<std::uint8_t>(item.tone));
    out.active = item.active;
    out.has_panel = item.has_panel;
    out.show_divider = show_divider;
    return out;
}

inline OwnedPanelRow MakeOwnedPanelRow(const proto::shell::PanelControl &ctrl)
{
    OwnedPanelRow out;
    out.control_id = ctrl.control_id;
    out.kind = static_cast<double>(static_cast<std::uint8_t>(ctrl.kind));
    out.icon_name = ctrl.icon;
    out.title = ctrl.title;
    out.subtitle = ctrl.subtitle;
    out.value_text = ctrl.value_text;
    out.checked = ctrl.checked;
    out.number_value = ctrl.number_value;
    out.min_value = ctrl.min_value;
    out.max_value = ctrl.max_value > ctrl.min_value ? ctrl.max_value : ctrl.min_value + 100.0;
    out.progress_ratio =
        std::clamp((out.number_value - out.min_value) / (out.max_value - out.min_value), 0.0, 1.0);
    out.tone = static_cast<double>(static_cast<std::uint8_t>(ctrl.tone));
    if (!ctrl.options.empty()) {
        out.has_opt0 = true;
        out.opt0_id = ctrl.options[0].id;
        out.opt0_label = ctrl.options[0].label;
        out.opt0_value = ctrl.options[0].value;
        out.opt0_icon = ctrl.options[0].icon;
        out.opt0_selected = ctrl.options[0].selected;
        out.opt0_has_progress = ctrl.options[0].progress >= 0.0;
        out.opt0_progress = std::clamp(ctrl.options[0].progress, 0.0, 1.0);
        out.opt0_has_chevron = ctrl.options[0].has_chevron;
    }
    if (ctrl.options.size() > 1U) {
        out.has_opt1 = true;
        out.opt1_id = ctrl.options[1].id;
        out.opt1_label = ctrl.options[1].label;
        out.opt1_value = ctrl.options[1].value;
        out.opt1_icon = ctrl.options[1].icon;
        out.opt1_selected = ctrl.options[1].selected;
        out.opt1_has_progress = ctrl.options[1].progress >= 0.0;
        out.opt1_progress = std::clamp(ctrl.options[1].progress, 0.0, 1.0);
        out.opt1_has_chevron = ctrl.options[1].has_chevron;
    }
    if (ctrl.options.size() > 2U) {
        out.has_opt2 = true;
        out.opt2_id = ctrl.options[2].id;
        out.opt2_label = ctrl.options[2].label;
        out.opt2_value = ctrl.options[2].value;
        out.opt2_icon = ctrl.options[2].icon;
        out.opt2_selected = ctrl.options[2].selected;
    }
    return out;
}

} // namespace prism::dock
