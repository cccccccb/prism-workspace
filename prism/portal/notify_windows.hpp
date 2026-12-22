#pragma once

#include "notify_model.hpp"
#include "portal_types.hpp"

#include "prism/lumen/runtime.hpp"
#include "prism/sdk/client_application.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <poll.h>
#include <string>
#include <vector>

namespace prism::portal {

using NotifyReportCallback = std::function<void(NotifyReport)>;

class NotifyDesktopWindow {
public:
    NotifyDesktopWindow(std::shared_ptr<const ir::CompiledPackageIR> ir,
                        NotifyReportCallback on_report);
    ~NotifyDesktopWindow();

    NotifyDesktopWindow(const NotifyDesktopWindow &) = delete;
    NotifyDesktopWindow &operator=(const NotifyDesktopWindow &) = delete;

    bool Push(NotifyEntry entry, const PortalWindowConfig &config);
    void CloseById(std::uint64_t id);
    void CloseAll() noexcept;
    void CollectWakeFds(std::vector<pollfd> &out) const;
    void Pump();

    bool Active() const noexcept
    {
        return opened_ && !queue_.Empty();
    }

    bool HasActiveTimers() const noexcept
    {
        return opened_ && queue_.HasActiveTimers();
    }

private:
    bool OpenWindow(const PortalWindowConfig &config);
    void BindLumenSchema();
    void SyncQueueToSession();
    void FlushUi();
    void HandleActivation(const runtime::Activation &activation);
    void HandleHover(const runtime::EventBinding &binding);
    void DispatchTypedAction(const lumen::TypedActionEvent &event);

    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    NotifyReportCallback on_report_;
    DesktopNotifyQueue queue_;
    lumen::LumenSession session_;
    std::unique_ptr<sdk::ClientApplication> app_;
    bool schema_bound_{false};
    bool opened_{false};
    bool ui_dirty_{false};
    lumen::BatchDelta pending_delta_{};
    std::chrono::steady_clock::time_point last_tick_{};
    std::int64_t progress_accum_ms_{0};
};

class NotifyToastWindow {
public:
    NotifyToastWindow(NotifyEntry entry, std::shared_ptr<const ir::CompiledPackageIR> ir,
                      const PortalWindowConfig &config, NotifyReportCallback on_report);
    ~NotifyToastWindow();

    NotifyToastWindow(const NotifyToastWindow &) = delete;
    NotifyToastWindow &operator=(const NotifyToastWindow &) = delete;

    bool Open();
    void Close() noexcept;
    void CollectWakeFds(std::vector<pollfd> &out) const;
    bool Pump();

    bool Finished() const noexcept
    {
        return finished_;
    }

    std::uint64_t NotificationId() const noexcept
    {
        return entry_.id;
    }

    const std::string &ParentWindow() const noexcept
    {
        return entry_.parent_window;
    }

    bool HasActiveTimer() const noexcept
    {
        return opened_ && !finished_ && entry_.timeout_ms > 0U && !entry_.hovered;
    }

private:
    void BindLumenSchema();
    void SyncEntryToSession();
    void FlushUi();
    void FinishClosed(proto::notify::CloseReason reason);
    void InvokeAction(std::size_t index);
    void HandleActivation(const runtime::Activation &activation);
    void HandleHover(const runtime::EventBinding &binding);
    void DispatchTypedAction(const lumen::TypedActionEvent &event);

    NotifyEntry entry_;
    ToastGeometry geom_{};
    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    PortalWindowConfig config_;
    NotifyReportCallback on_report_;
    lumen::LumenSession session_;
    std::unique_ptr<sdk::ClientApplication> app_;
    bool opened_{false};
    bool finished_{false};
    bool ui_dirty_{false};
    lumen::BatchDelta pending_delta_{};
    std::chrono::steady_clock::time_point last_tick_{};
};

} // namespace prism::portal
