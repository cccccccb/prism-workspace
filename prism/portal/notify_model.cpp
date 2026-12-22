#include "notify_model.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace prism::portal {

namespace {

constexpr std::size_t kMaxActions = 2U;

std::string DefaultIconForTone(proto::notify::Tone tone)
{
    static constexpr std::array<std::pair<proto::notify::Tone, std::string_view>, 4> kToneIcons = {{
        {proto::notify::Tone::Info, "info"},
        {proto::notify::Tone::Success, "check"},
        {proto::notify::Tone::Warning, "warning"},
        {proto::notify::Tone::Error, "error"},
    }};

    for (const auto &[key, name] : kToneIcons) {
        if (key == tone) {
            return std::string(name);
        }
    }
    return "info";
}

} // namespace

NotifyEntry BuildNotifyEntry(const proto::notify::DispatchEvent &event)
{
    NotifyEntry entry;
    entry.id = event.notification_id;
    entry.tone = event.request.tone;
    entry.icon_name = event.request.icon.empty()
                          ? DefaultIconForTone(static_cast<proto::notify::Tone>(entry.tone))
                          : event.request.icon;
    entry.title = event.request.title;
    entry.message = event.request.message;
    entry.parent_window = event.request.parent_window;
    entry.timeout_ms = event.request.timeout_ms;
    entry.remaining_ms = static_cast<std::int64_t>(event.request.timeout_ms);

    const std::size_t action_count =
        std::min<std::size_t>(event.request.actions.size(), kMaxActions);
    entry.actions.reserve(action_count);
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto &src = event.request.actions[i];
        entry.actions.push_back({src.id, src.label, src.is_primary});
    }
    return entry;
}

double ComputeProgressRatio(const NotifyEntry &entry) noexcept
{
    if (entry.timeout_ms == 0U || entry.remaining_ms <= 0) {
        return 0.0;
    }
    return std::clamp(
        static_cast<double>(entry.remaining_ms) / static_cast<double>(entry.timeout_ms), 0.0, 1.0);
}

bool DesktopNotifyQueue::Push(NotifyEntry entry)
{
    Remove(entry.id);
    if (visible_.size() < kMaxVisible) {
        visible_.push_back(std::move(entry));
        return true;
    }
    pending_.push_back(std::move(entry));
    return false;
}

bool DesktopNotifyQueue::Remove(std::uint64_t id)
{
    bool changed = false;
    const auto vis_removed =
        std::erase_if(visible_, [id](const NotifyEntry &item) { return item.id == id; });
    if (vis_removed > 0U) {
        changed = true;
        PromotePending();
    }
    std::erase_if(pending_, [id](const NotifyEntry &item) { return item.id == id; });
    return changed;
}

bool DesktopNotifyQueue::SetHovered(std::uint64_t id, bool hovered)
{
    for (auto &item : visible_) {
        if (item.id == id) {
            if (item.hovered == hovered) {
                return false;
            }
            item.hovered = hovered;
            return true;
        }
    }
    return false;
}

std::optional<NotifyReport> DesktopNotifyQueue::InvokeAction(std::uint64_t id,
                                                             std::size_t action_index)
{
    for (auto it = visible_.begin(); it != visible_.end(); ++it) {
        if (it->id != id) {
            continue;
        }
        if (action_index >= it->actions.size()) {
            return std::nullopt;
        }
        NotifyReport report;
        report.notification_id = id;
        report.kind = "action";
        report.action_id = it->actions[action_index].id;
        report.close_reason = proto::notify::CloseReason::ActionInvoked;
        visible_.erase(it);
        PromotePending();
        return report;
    }
    return std::nullopt;
}

std::optional<NotifyReport> DesktopNotifyQueue::Dismiss(std::uint64_t id)
{
    for (auto it = visible_.begin(); it != visible_.end(); ++it) {
        if (it->id != id) {
            continue;
        }
        NotifyReport report;
        report.notification_id = id;
        report.kind = "closed";
        report.close_reason = proto::notify::CloseReason::Dismissed;
        visible_.erase(it);
        PromotePending();
        return report;
    }
    return std::nullopt;
}

std::vector<NotifyReport> DesktopNotifyQueue::AdvanceTimers(std::int64_t elapsed_ms)
{
    std::vector<NotifyReport> expired;
    if (elapsed_ms <= 0) {
        return expired;
    }

    for (auto it = visible_.begin(); it != visible_.end();) {
        if (it->timeout_ms == 0U || it->hovered) {
            ++it;
            continue;
        }
        it->remaining_ms -= elapsed_ms;
        if (it->remaining_ms <= 0) {
            expired.push_back(
                NotifyReport{it->id, "closed", {}, proto::notify::CloseReason::Expired});
            it = visible_.erase(it);
        } else {
            ++it;
        }
    }

    if (!expired.empty()) {
        PromotePending();
    }
    return expired;
}

bool DesktopNotifyQueue::HasActiveTimers() const noexcept
{
    return std::any_of(visible_.begin(), visible_.end(), [](const NotifyEntry &item) {
        return item.timeout_ms > 0U && !item.hovered;
    });
}

void DesktopNotifyQueue::PromotePending()
{
    while (visible_.size() < kMaxVisible && !pending_.empty()) {
        visible_.push_back(std::move(pending_.front()));
        pending_.pop_front();
    }
}

} // namespace prism::portal
