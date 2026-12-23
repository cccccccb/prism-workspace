#include "shell_host_model.hpp"

#include <algorithm>

namespace prism::topbar {

namespace {

std::string_view SlotLabel(proto::shell::Slot slot) noexcept
{
    switch (slot) {
    case proto::shell::Slot::TopbarAi:
        return "Aurora AI";
    case proto::shell::Slot::TopbarLeft:
        return "Left";
    case proto::shell::Slot::TopbarCenter:
        return "Center";
    case proto::shell::Slot::TopbarRight:
        return "Right";
    case proto::shell::Slot::DockLeft:
        return "Dock Left";
    case proto::shell::Slot::DockRight:
        return "Dock Right";
    }
    return "Slot";
}

} // namespace

void ShellHostModel::ResetItems(const std::vector<proto::shell::ShellItem> &items)
{
    items_.clear();
    for (const auto &item : items) {
        items_.insert_or_assign(item.item_id, item);
    }
}

bool ShellHostModel::ApplySlotEvent(const proto::shell::SlotEvent &event)
{
    if (event.kind == proto::shell::SlotEventKind::Removed) {
        return items_.erase(event.item_id) > 0U;
    }

    if (event.kind == proto::shell::SlotEventKind::Upserted) {
        items_.insert_or_assign(event.item_id, event.item);
        return true;
    }

    return false;
}

std::vector<proto::shell::ShellItem> ShellHostModel::ItemsForSlot(proto::shell::Slot slot) const
{
    std::vector<proto::shell::ShellItem> out;
    for (const auto &[id, item] : items_) {
        (void)id;
        if (item.slot == slot && item.visible) {
            out.push_back(item);
        }
    }

    std::sort(out.begin(), out.end(),
              [](const proto::shell::ShellItem &a, const proto::shell::ShellItem &b) {
                  if (a.order != b.order) {
                      return a.order < b.order;
                  }
                  return a.item_id < b.item_id;
              });
    return out;
}

AiPresenceState ShellHostModel::ComputeAiPresence(bool wm_ai_active,
                                                  std::string_view wm_ai_label) const
{
    AiPresenceState state;
    const auto ai_items = ItemsForSlot(proto::shell::Slot::TopbarAi);
    for (const auto &item : ai_items) {
        if (item.active) {
            state.active = true;
            state.label = item.label;
            break;
        }
    }

    if (wm_ai_active) {
        state.active = true;
        if (!wm_ai_label.empty()) {
            state.label = std::string(wm_ai_label);
        }
    }

    if (state.active && state.label.empty()) {
        state.label = "AI Active";
    }
    return state;
}

proto::shell::ShellPanel ShellHostModel::BuildIdentityPanel() const
{
    proto::shell::ShellPanel panel;
    panel.item_id = std::string(kIdentityPanelId);
    panel.title = "Prism Desktop";
    panel.subtitle = "Plugin-Driven Topbar Shell";
    panel.width = 320U;

    proto::shell::PanelControl hdr;
    hdr.control_id = "hdr_plugins";
    hdr.kind = proto::shell::ControlKind::Header;
    hdr.title = "Registered Topbar Plugins";
    hdr.value_text = std::to_string(items_.size());
    panel.controls.push_back(std::move(hdr));

    std::vector<const proto::shell::ShellItem *> sorted;
    sorted.reserve(items_.size());
    for (const auto &[id, item] : items_) {
        (void)id;
        sorted.push_back(&item);
    }
    std::sort(sorted.begin(), sorted.end(),
              [](const proto::shell::ShellItem *a, const proto::shell::ShellItem *b) {
                  if (a->slot != b->slot) {
                      return static_cast<std::uint8_t>(a->slot) <
                             static_cast<std::uint8_t>(b->slot);
                  }
                  if (a->order != b->order) {
                      return a->order < b->order;
                  }
                  return a->item_id < b->item_id;
              });

    if (sorted.empty()) {
        proto::shell::PanelControl empty;
        empty.control_id = "empty_plugins";
        empty.kind = proto::shell::ControlKind::EmptyState;
        empty.icon = "layers";
        empty.title = "Waiting for shell plugins";
        empty.subtitle = "Services register status items dynamically via prism.shell.";
        panel.controls.push_back(std::move(empty));
        return panel;
    }

    for (const auto *item : sorted) {
        proto::shell::PanelControl row;
        row.control_id = "plugin:" + item->item_id;
        row.kind = proto::shell::ControlKind::InfoRow;
        row.icon = item->icon.empty() ? "layers" : item->icon;
        row.title = item->panel_title.empty() ? item->item_id : item->panel_title;
        row.value_text = std::string(SlotLabel(item->slot));
        row.tone = item->active ? item->tone : proto::shell::Tone::Normal;
        panel.controls.push_back(std::move(row));
    }

    return panel;
}

const proto::shell::ShellItem *ShellHostModel::FindItem(std::string_view item_id) const noexcept
{
    const auto it = items_.find(std::string(item_id));
    if (it == items_.end()) {
        return nullptr;
    }
    return &it->second;
}

double ShellHostModel::EstimatePanelHeight(const proto::shell::ShellPanel &panel) noexcept
{
    // Exact vertical sum matching topbar.prism:
    // Popup padding (28) + Header (36 or 24) + Separator (1) + 2 outer VStack gaps (20) + 4px
    // cushion.
    double total = panel.subtitle.empty() ? 77.0 : 89.0;
    if (panel.controls.size() > 1U) {
        total += static_cast<double>(panel.controls.size() - 1U) * 8.0;
    }

    for (const auto &ctrl : panel.controls) {
        switch (ctrl.kind) {
        case proto::shell::ControlKind::Header:
            total += 20.0;
            break;
        case proto::shell::ControlKind::InfoRow:
            total += 28.0;
            break;
        case proto::shell::ControlKind::ToggleRow:
            total += 52.0;
            break;
        case proto::shell::ControlKind::ActionRow:
            total += 48.0;
            break;
        case proto::shell::ControlKind::NotificationRow:
            if (!ctrl.options.empty()) {
                total += 96.0;
            } else if (!ctrl.subtitle.empty()) {
                total += 64.0;
            } else {
                total += 44.0;
            }
            break;
        case proto::shell::ControlKind::Separator:
            total += 1.0;
            break;
        case proto::shell::ControlKind::EmptyState:
            total += 86.0;
            break;
        case proto::shell::ControlKind::StatTiles:
            total += 64.0;
            break;
        case proto::shell::ControlKind::MetricBar:
            total += 44.0;
            break;
        case proto::shell::ControlKind::SliderRow:
        case proto::shell::ControlKind::SegmentedRow:
            total += 52.0;
            break;
        }
    }

    return std::clamp(total, 140.0, 440.0);
}

} // namespace prism::topbar
