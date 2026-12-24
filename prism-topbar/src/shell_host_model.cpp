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
    if (!ai_items.empty()) {
        state.label_motion = ai_items.front().label_motion;
    }
    for (const auto &item : ai_items) {
        if (item.active) {
            state.active = true;
            state.label = item.label;
            state.label_motion = item.label_motion;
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

} // namespace prism::topbar
