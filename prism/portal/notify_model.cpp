#include "notify_model.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace prism::portal {

namespace {

// Layout metrics mirroring prism/portal/ui/notify_desktop.prism and notify_toast.prism.
namespace metrics {

constexpr std::size_t kMaxActions = 2U;

// Action button sizing (font: 12.5, height: 30, horizontal padding: 14 * 2).
constexpr double kActionPaddingX = 28.0;
constexpr double kActionCharAdvance = 7.4;
constexpr double kActionMinWidth = 72.0;
constexpr double kActionMaxWidth = 148.0;
constexpr double kActionHeight = 30.0;

// Desktop notification card sizing (matches notify_desktop.prism).
constexpr double kDesktopCardWidth = 360.0;
constexpr double kDesktopPaddingX = 16.0;
constexpr double kDesktopPaddingY = 18.0;
constexpr double kDesktopBadgeSize = 36.0;
constexpr double kDesktopCloseBtnSize = 22.0;
constexpr double kDesktopHeaderGap = 12.0;
constexpr double kDesktopTitleLineHeight = 20.0;
constexpr double kDesktopTitleBodyGap = 4.0;
constexpr double kDesktopMessageLineHeight = 19.0;
constexpr double kDesktopMessageCharAdvance = 6.6;
constexpr std::size_t kDesktopMessageMaxLines = 2U;
constexpr double kDesktopSectionGap = 12.0;
constexpr double kDesktopDurationBarHeight = 3.0;

constexpr double kDesktopTextColumnWidth = kDesktopCardWidth - 2.0 * kDesktopPaddingX -
                                           kDesktopBadgeSize - kDesktopCloseBtnSize -
                                           2.0 * kDesktopHeaderGap;
constexpr double kDesktopCharsPerLine = kDesktopTextColumnWidth / kDesktopMessageCharAdvance;

// Window toast sizing (matches notify_toast.prism).
constexpr double kToastPaddingX = 16.0;
constexpr double kToastBadgeSize = 34.0;
constexpr double kToastCloseBtnSize = 24.0;
constexpr double kToastItemGap = 12.0;
constexpr double kToastActionGap = 10.0;
constexpr double kToastCharAdvance = 7.4;
constexpr double kToastTextMinWidth = 140.0;
constexpr double kToastTextMaxWidth = 270.0;
constexpr double kToastMinWidth = 340.0;
constexpr double kToastMaxWidth = 520.0;
constexpr int kToastTitleOnlyHeight = 60;
constexpr int kToastWithMessageHeight = 68;

// UTF-8 visual width multiplier: ASCII = 1.0 column, multi-byte (e.g. CJK) = 1.8 columns.
constexpr double kAsciiVisualUnits = 1.0;
constexpr double kWideVisualUnits = 1.8;

} // namespace metrics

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

double EstimateVisualUnits(std::string_view text) noexcept
{
    double units = 0.0;
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0x80U) == 0U) {
            units += metrics::kAsciiVisualUnits;
            ++i;
            continue;
        }

        std::size_t step = 1U;
        if ((byte & 0xE0U) == 0xC0U) {
            step = 2U;
        } else if ((byte & 0xF0U) == 0xE0U) {
            step = 3U;
        } else if ((byte & 0xF8U) == 0xF0U) {
            step = 4U;
        }
        units += metrics::kWideVisualUnits;
        i += std::min(step, text.size() - i);
    }
    return units;
}

double EstimateActionWidth(std::string_view label) noexcept
{
    const double raw =
        metrics::kActionPaddingX + EstimateVisualUnits(label) * metrics::kActionCharAdvance;
    return std::clamp(std::ceil(raw), metrics::kActionMinWidth, metrics::kActionMaxWidth);
}

std::size_t EstimateDesktopMsgLines(std::string_view text) noexcept
{
    if (text.empty()) {
        return 0U;
    }
    if (text.find('\n') != std::string_view::npos) {
        return metrics::kDesktopMessageMaxLines;
    }
    return EstimateVisualUnits(text) > metrics::kDesktopCharsPerLine
               ? metrics::kDesktopMessageMaxLines
               : 1U;
}

double ComputeDesktopHeaderHeight(std::string_view message) noexcept
{
    const std::size_t msg_lines = EstimateDesktopMsgLines(message);
    const double msg_block_h =
        msg_lines > 0U ? (metrics::kDesktopTitleBodyGap +
                          static_cast<double>(msg_lines) * metrics::kDesktopMessageLineHeight)
                       : 0.0;
    const double text_h = metrics::kDesktopTitleLineHeight + msg_block_h;
    return std::max(metrics::kDesktopBadgeSize, text_h);
}

double ComputeDesktopCardHeight(double header_height, bool has_actions,
                                bool has_duration_bar) noexcept
{
    double card_h = 2.0 * metrics::kDesktopPaddingY + header_height;
    if (has_actions) {
        card_h += metrics::kDesktopSectionGap + metrics::kActionHeight;
    }
    if (has_duration_bar) {
        card_h += metrics::kDesktopDurationBarHeight;
    }
    return std::ceil(card_h);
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
        std::min<std::size_t>(event.request.actions.size(), metrics::kMaxActions);
    entry.actions.reserve(action_count);
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto &src = event.request.actions[i];
        entry.actions.push_back(
            {src.id, src.label, src.is_primary, EstimateActionWidth(src.label)});
    }

    entry.header_height = ComputeDesktopHeaderHeight(entry.message);
    entry.card_height = ComputeDesktopCardHeight(entry.header_height, !entry.actions.empty(),
                                                 entry.timeout_ms > 0U);
    return entry;
}

ToastGeometry ComputeToastGeometry(const NotifyEntry &entry) noexcept
{
    double actions_w = 0.0;
    for (const auto &act : entry.actions) {
        actions_w += act.width + metrics::kToastActionGap;
    }

    const double text_units =
        std::max(EstimateVisualUnits(entry.title), EstimateVisualUnits(entry.message));
    const double text_w = std::clamp(text_units * metrics::kToastCharAdvance,
                                     metrics::kToastTextMinWidth, metrics::kToastTextMaxWidth);
    const double chrome_w = 2.0 * metrics::kToastPaddingX + metrics::kToastBadgeSize +
                            metrics::kToastCloseBtnSize + 2.0 * metrics::kToastItemGap;
    const double raw_w = chrome_w + text_w + actions_w;
    const int width = static_cast<int>(
        std::clamp(std::ceil(raw_w), metrics::kToastMinWidth, metrics::kToastMaxWidth));
    const int height =
        entry.message.empty() ? metrics::kToastTitleOnlyHeight : metrics::kToastWithMessageHeight;
    return {width, height};
}

double ComputeProgressWidth(const NotifyEntry &entry, double full_width) noexcept
{
    if (entry.timeout_ms == 0U || entry.remaining_ms <= 0) {
        return 0.0;
    }
    const double ratio = std::clamp(
        static_cast<double>(entry.remaining_ms) / static_cast<double>(entry.timeout_ms), 0.0, 1.0);
    return std::round(full_width * ratio);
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
