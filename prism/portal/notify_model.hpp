#pragma once

#include "prism/protocols/notify.hpp"

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::portal {

struct NotifyActionView {
    std::string id;
    std::string label;
    bool is_primary{false};
    double width{72.0};
};

struct NotifyEntry {
    std::uint64_t id{0};
    std::uint8_t tone{0};
    std::string icon_name;
    std::string title;
    std::string message;
    std::string parent_window;
    std::uint32_t timeout_ms{4000};
    std::int64_t remaining_ms{4000};
    bool hovered{false};
    std::vector<NotifyActionView> actions;
    double header_height{36.0};
    double card_height{70.0};
};

struct NotifyReport {
    std::uint64_t notification_id{0};
    std::string kind; // "action" | "closed"
    std::string action_id;
    proto::notify::CloseReason close_reason{proto::notify::CloseReason::Dismissed};
};

struct ToastGeometry {
    int width{380};
    int height{60};
};

NotifyEntry BuildNotifyEntry(const proto::notify::DispatchEvent &event);
ToastGeometry ComputeToastGeometry(const NotifyEntry &entry) noexcept;
double ComputeProgressWidth(const NotifyEntry &entry, double full_width) noexcept;

class DesktopNotifyQueue {
public:
    static constexpr std::size_t kMaxVisible = 4U;

    bool Push(NotifyEntry entry);
    bool Remove(std::uint64_t id);
    bool SetHovered(std::uint64_t id, bool hovered);

    std::optional<NotifyReport> InvokeAction(std::uint64_t id, std::size_t action_index);
    std::optional<NotifyReport> Dismiss(std::uint64_t id);
    std::vector<NotifyReport> AdvanceTimers(std::int64_t elapsed_ms);

    const std::vector<NotifyEntry> &Visible() const noexcept
    {
        return visible_;
    }

    bool Empty() const noexcept
    {
        return visible_.empty() && pending_.empty();
    }

    bool HasActiveTimers() const noexcept;

private:
    void PromotePending();

    std::vector<NotifyEntry> visible_;
    std::deque<NotifyEntry> pending_;
};

} // namespace prism::portal
