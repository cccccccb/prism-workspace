#include "notify_provider.hpp"

#include "prism/protocols/settings.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <iostream>
#include <string_view>
#include <utility>

namespace prism::portal {

namespace {

constexpr std::size_t kMaxHistory = 30U;
constexpr std::size_t kMaxPanelRows = 20U;
constexpr std::string_view kShellItemId = "system.notify";
constexpr std::string_view kDndSettingKey = "system.notify.dnd";

std::uint64_t NowEpochMs() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

proto::shell::Tone MapShellTone(proto::notify::Tone tone) noexcept
{
    switch (tone) {
    case proto::notify::Tone::Info:
        return proto::shell::Tone::Accent;
    case proto::notify::Tone::Success:
        return proto::shell::Tone::Success;
    case proto::notify::Tone::Warning:
        return proto::shell::Tone::Warning;
    case proto::notify::Tone::Error:
        return proto::shell::Tone::Danger;
    }
    return proto::shell::Tone::Normal;
}

std::string FormatRelativeTime(std::uint64_t created_ms, std::uint64_t now_ms)
{
    if (now_ms <= created_ms) {
        return "now";
    }
    const std::uint64_t diff_sec = (now_ms - created_ms) / 1000U;
    if (diff_sec < 60U) {
        return "now";
    }
    if (diff_sec < 3600U) {
        return std::to_string(diff_sec / 60U) + "m";
    }
    if (diff_sec < 86400U) {
        return std::to_string(diff_sec / 3600U) + "h";
    }
    return std::to_string(diff_sec / 86400U) + "d";
}

bool ParseNotificationControlId(std::string_view control_id, std::uint64_t &out_id) noexcept
{
    if (!control_id.starts_with("n:") || control_id.size() <= 2U) {
        return false;
    }
    const std::string_view digits = control_id.substr(2U);
    std::uint64_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), parsed);
    if (ec != std::errc{} || ptr != digits.data() + digits.size() || parsed == 0U) {
        return false;
    }
    out_id = parsed;
    return true;
}

bool ParseBoolJson(std::string_view value_json, bool &out_value) noexcept
{
    if (value_json == "true") {
        out_value = true;
        return true;
    }
    if (value_json == "false") {
        out_value = false;
        return true;
    }
    return false;
}

} // namespace

void NotifyProvider::OnConnected()
{
    shell_registered_ = false;
    dnd_get_req_id_ = 0;
    dnd_sub_id_ = 0;
    shell_actions_sub_id_ = 0;

    if (!client_.Connected()) {
        return;
    }

    const auto get_bytes = proto::EncodeDto(proto::settings::Get{std::string(kDndSettingKey)});
    dnd_get_req_id_ = client_.SendCall(
        proto::settings::kServiceId, static_cast<std::uint32_t>(proto::settings::Method::Get),
        get_bytes, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    const auto watch_dnd =
        proto::EncodeDto(proto::settings::WatchChanged{std::string(kDndSettingKey)});
    dnd_sub_id_ = client_.SendSubscribe(
        proto::settings::kServiceId, static_cast<std::uint32_t>(proto::settings::Topic::Changed),
        watch_dnd, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    const auto watch_actions = proto::EncodeDto(proto::shell::WatchActions{});
    shell_actions_sub_id_ = client_.SendSubscribe(
        proto::shell::kServiceId, static_cast<std::uint32_t>(proto::shell::Topic::ActionEvents),
        watch_actions, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    PublishShellItem(true);
    PublishShellPanel();
    (void)client_.Flush();
}

bool NotifyProvider::HandleServiceReply(const svc::Frame &frame)
{
    if (dnd_get_req_id_ != 0U && frame.header.req_id == dnd_get_req_id_) {
        dnd_get_req_id_ = 0U;
        if (frame.header.status_code == static_cast<std::uint32_t>(svc::Status::Ok)) {
            proto::settings::GetReply reply;
            bool parsed = false;
            if (proto::DecodeDto(frame.payload, reply) && reply.found &&
                ParseBoolJson(reply.entry.value_json, parsed)) {
                SetDndEnabled(parsed, false);
            }
        }
        return true;
    }
    if (frame.header.service_id == static_cast<std::uint32_t>(proto::shell::kServiceId) &&
        frame.header.status_code != static_cast<std::uint32_t>(svc::Status::Ok)) {
        std::cerr << "prism-portal: prism.shell call failed (method=" << frame.header.method_id
                  << ", status=" << frame.header.status_code << ")\n";
        return true;
    }
    return false;
}

bool NotifyProvider::HandleServiceEvent(const svc::Frame &frame)
{
    if (dnd_sub_id_ != 0U && frame.header.req_id == dnd_sub_id_) {
        proto::settings::ChangedEvent ev;
        if (proto::DecodeDto(frame.payload, ev) && ev.key == kDndSettingKey) {
            bool parsed = false;
            if (ev.removed) {
                SetDndEnabled(false, false);
            } else if (ParseBoolJson(ev.value_json, parsed)) {
                SetDndEnabled(parsed, false);
            }
        }
        return true;
    }

    if (shell_actions_sub_id_ != 0U && frame.header.req_id == shell_actions_sub_id_) {
        proto::shell::ActionEvent ev;
        if (proto::DecodeDto(frame.payload, ev) && ev.item_id == kShellItemId) {
            HandleShellAction(ev);
        }
        return true;
    }

    return false;
}

void NotifyProvider::RecordHistory(std::uint64_t id, std::uint64_t caller_client_id,
                                   const std::string &replace_key, const NotifyEntry &entry)
{
    if (!replace_key.empty()) {
        std::erase_if(history_, [caller_client_id, &replace_key](const HistoryItem &item) {
            return item.caller_client_id == caller_client_id && item.replace_key == replace_key;
        });
    }

    HistoryItem item;
    item.id = id;
    item.caller_client_id = caller_client_id;
    item.replace_key = replace_key;
    item.tone = entry.tone;
    item.icon_name = entry.icon_name;
    item.title = entry.title;
    item.message = entry.message;
    item.created_epoch_ms = NowEpochMs();
    item.unread = true;
    item.actions = entry.actions;

    history_.push_front(std::move(item));
    while (history_.size() > kMaxHistory) {
        history_.pop_back();
    }
}

void NotifyProvider::RemoveFromHistory(std::uint64_t id)
{
    std::erase_if(history_, [id](const HistoryItem &item) { return item.id == id; });
}

void NotifyProvider::HandleShellAction(const proto::shell::ActionEvent &ev)
{
    if (ev.action == "opened") {
        bool any_unread = false;
        for (auto &item : history_) {
            if (item.unread) {
                item.unread = false;
                any_unread = true;
            }
        }
        if (any_unread) {
            PublishShellItem(false);
        }
        PublishShellPanel();
        return;
    }

    if (ev.control_id == "dnd" && (ev.action == "toggle" || ev.action == "click")) {
        bool next = !dnd_enabled_;
        if (ev.value == "true") {
            next = true;
        } else if (ev.value == "false") {
            next = false;
        }
        SetDndEnabled(next, true);
        return;
    }

    if (ev.action == "clear_all" ||
        (ev.action == "header_action" && ev.control_id == "clear_all")) {
        history_.clear();
        PublishShellItem(false);
        PublishShellPanel();
        return;
    }

    std::uint64_t nid = 0;
    if (!ParseNotificationControlId(ev.control_id, nid)) {
        return;
    }

    if (ev.action == "dismiss") {
        RemoveFromHistory(nid);
        if (const auto it = active_.find(nid); it != active_.end()) {
            const std::uint64_t owner = it->second.caller_client_id;
            active_.erase(it);
            CloseVisual(nid);
            proto::notify::ClientEvent closed;
            closed.notification_id = nid;
            closed.kind = "closed";
            closed.close_reason = proto::notify::CloseReason::Dismissed;
            EmitClientEvent(owner, closed);
        }
        PublishShellItem(false);
        PublishShellPanel();
        return;
    }

    if (ev.action == "option" && !ev.value.empty()) {
        std::uint64_t owner = 0U;
        bool valid_action = false;
        for (const auto &item : history_) {
            if (item.id == nid) {
                owner = item.caller_client_id;
                for (const auto &act : item.actions) {
                    if (act.id == ev.value) {
                        valid_action = true;
                        break;
                    }
                }
                break;
            }
        }
        if (valid_action && owner != 0U) {
            proto::notify::ClientEvent act_ev;
            act_ev.notification_id = nid;
            act_ev.kind = "action";
            act_ev.action_id = ev.value;
            EmitClientEvent(owner, act_ev);
        }
        active_.erase(nid);
        CloseVisual(nid);
        RemoveFromHistory(nid);
        PublishShellItem(false);
        PublishShellPanel();
    }
}

void NotifyProvider::SetDndEnabled(bool enabled, bool persist)
{
    const bool changed = (dnd_enabled_ != enabled);
    dnd_enabled_ = enabled;

    if (persist && client_.Connected()) {
        proto::settings::Set set_req;
        set_req.key = std::string(kDndSettingKey);
        set_req.value_json = enabled ? "true" : "false";
        const auto bytes = proto::EncodeDto(set_req);
        (void)client_.SendCall(proto::settings::kServiceId,
                               static_cast<std::uint32_t>(proto::settings::Method::Set), bytes,
                               static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    }

    if (changed || !shell_registered_) {
        PublishShellItem(!shell_registered_);
        PublishShellPanel();
    }
}

void NotifyProvider::PublishShellItem(bool register_item)
{
    if (!client_.Connected()) {
        return;
    }

    std::uint32_t unread = 0U;
    for (const auto &item : history_) {
        if (item.unread) {
            ++unread;
        }
    }

    proto::shell::ShellItem item;
    item.item_id = std::string(kShellItemId);
    item.slot = proto::shell::Slot::TopbarRight;
    item.order = 900;
    item.kind = proto::shell::ItemKind::BadgeIcon;
    item.icon = dnd_enabled_ ? "bell-off" : "bell";
    item.tooltip = dnd_enabled_ ? "Notifications (Do Not Disturb)" : "Notifications";
    item.badge_count = unread;
    item.tone = dnd_enabled_
                    ? proto::shell::Tone::Normal
                    : (unread > 0U ? proto::shell::Tone::Accent : proto::shell::Tone::Normal);
    item.active = dnd_enabled_ || unread > 0U;
    item.visible = true;
    item.has_panel = true;
    item.panel_title = "Notifications";
    item.panel_width = 360U;

    if (register_item || !shell_registered_) {
        const auto bytes = proto::EncodeDto(proto::shell::RegisterItem{std::move(item)});
        (void)client_.SendCall(proto::shell::kServiceId,
                               static_cast<std::uint32_t>(proto::shell::Method::RegisterItem),
                               bytes, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
        shell_registered_ = true;
    } else {
        const auto bytes = proto::EncodeDto(proto::shell::UpdateItem{std::move(item)});
        (void)client_.SendCall(proto::shell::kServiceId,
                               static_cast<std::uint32_t>(proto::shell::Method::UpdateItem), bytes,
                               static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    }
    (void)client_.Flush();
}

void NotifyProvider::PublishShellPanel()
{
    if (!client_.Connected() || !shell_registered_) {
        return;
    }

    const std::uint64_t now_ms = NowEpochMs();
    proto::shell::ShellPanel panel;
    panel.item_id = std::string(kShellItemId);
    panel.title = "Notifications";
    panel.width = 360U;
    if (dnd_enabled_) {
        panel.subtitle = "Do Not Disturb";
    } else if (history_.empty()) {
        panel.subtitle = "All caught up";
    } else {
        panel.subtitle = std::to_string(history_.size()) +
                         (history_.size() == 1U ? " notification" : " notifications");
    }
    if (!history_.empty()) {
        panel.header_action_id = "clear_all";
        panel.header_action_label = "Clear All";
    }

    proto::shell::PanelControl dnd_ctrl;
    dnd_ctrl.control_id = "dnd";
    dnd_ctrl.kind = proto::shell::ControlKind::ToggleRow;
    dnd_ctrl.icon = "moon";
    dnd_ctrl.title = "Do Not Disturb";
    dnd_ctrl.subtitle = "Silence floating desktop alerts";
    dnd_ctrl.checked = dnd_enabled_;
    panel.controls.push_back(std::move(dnd_ctrl));

    proto::shell::PanelControl sep;
    sep.control_id = "sep_top";
    sep.kind = proto::shell::ControlKind::Separator;
    panel.controls.push_back(std::move(sep));

    if (history_.empty()) {
        proto::shell::PanelControl empty;
        empty.control_id = "empty";
        empty.kind = proto::shell::ControlKind::EmptyState;
        empty.icon = dnd_enabled_ ? "bell-off" : "bell";
        empty.title = dnd_enabled_ ? "Do Not Disturb is on" : "No notifications";
        empty.subtitle = "Desktop alerts and status updates appear here.";
        panel.controls.push_back(std::move(empty));
    } else {
        const std::size_t count = std::min(history_.size(), kMaxPanelRows);
        for (std::size_t i = 0; i < count; ++i) {
            const auto &entry = history_[i];
            proto::shell::PanelControl row;
            row.control_id = "n:" + std::to_string(entry.id);
            row.kind = proto::shell::ControlKind::NotificationRow;
            row.icon = entry.icon_name.empty() ? "info" : entry.icon_name;
            row.title = entry.title;
            row.subtitle = entry.message;
            row.value_text = FormatRelativeTime(entry.created_epoch_ms, now_ms);
            row.tone = MapShellTone(entry.tone);
            row.dismiss_action_id = "dismiss";
            for (const auto &act : entry.actions) {
                row.options.push_back({act.id, act.label, {}, {}, act.is_primary});
            }
            panel.controls.push_back(std::move(row));
        }
    }

    const auto bytes = proto::EncodeDto(proto::shell::UpdatePanel{std::move(panel)});
    (void)client_.SendCall(proto::shell::kServiceId,
                           static_cast<std::uint32_t>(proto::shell::Method::UpdatePanel), bytes,
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

} // namespace prism::portal
