#pragma once

#include "notify_windows.hpp"

#include "prism/protocols/notify.hpp"
#include "prism/protocols/shell.hpp"
#include "prism/svc/service_provider.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <poll.h>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism::portal {

class NotifyProvider final : public svc::IServiceProviderHandler {
public:
    using WindowConfigBuilder = std::function<PortalWindowConfig()>;

    NotifyProvider(svc::ServiceClientConnection &client, svc::ServiceProviderHost &host,
                   std::shared_ptr<const ir::CompiledPackageIR> desktop_ir,
                   std::shared_ptr<const ir::CompiledPackageIR> toast_ir,
                   WindowConfigBuilder build_win_cfg);
    ~NotifyProvider() override;

    void OnConnected();
    bool HandleServiceReply(const svc::Frame &frame);
    bool HandleServiceEvent(const svc::Frame &frame);

    void HandleCall(const svc::ProviderCallContext &ctx) override;
    void HandleSubscribe(const svc::ProviderSubscribeContext &ctx) override;
    void HandleUnsubscribe(std::uint64_t proxy_sub_id) override;
    void OnCallerDisconnected(const svc::CallerContext &caller) override;

    void CollectWakeFds(std::vector<pollfd> &out) const;
    void PumpWindows();
    void ReapFinished();
    void ClearAll();

    bool HasActiveWindows() const noexcept;

private:
    struct ActiveNotification {
        std::uint64_t id{0};
        std::uint64_t caller_client_id{0};
        std::string replace_key;
        std::set<std::string> allowed_actions;
    };

    struct HistoryItem {
        std::uint64_t id{0};
        std::uint64_t caller_client_id{0};
        std::string replace_key;
        proto::notify::Tone tone{proto::notify::Tone::Info};
        std::string icon_name;
        std::string title;
        std::string message;
        std::uint64_t created_epoch_ms{0};
        bool unread{true};
        std::vector<NotifyActionView> actions;
    };

    struct CallerInspection {
        std::size_t active_count{0};
        std::uint64_t replaceable_id{0};
    };

    void HandleSend(const svc::ProviderCallContext &ctx);
    void HandleClose(const svc::ProviderCallContext &ctx);
    void HandleWindowReport(NotifyReport report);
    void CloseVisual(std::uint64_t notification_id);
    void EmitClientEvent(std::uint64_t caller_client_id, const proto::notify::ClientEvent &event);
    CallerInspection InspectCallerActive(std::uint64_t caller_client_id,
                                         std::string_view replace_key) const noexcept;

    void RecordHistory(std::uint64_t id, std::uint64_t caller_client_id,
                       const std::string &replace_key, const NotifyEntry &entry);
    void RemoveFromHistory(std::uint64_t id);
    void HandleShellAction(const proto::shell::ActionEvent &ev);
    void SetDndEnabled(bool enabled, bool persist);
    void PublishShellItem(bool register_item);
    void PublishShellPanel();

    svc::ServiceClientConnection &client_;
    svc::ServiceProviderHost &host_;
    std::shared_ptr<const ir::CompiledPackageIR> toast_ir_;
    WindowConfigBuilder build_win_cfg_;

    std::uint64_t next_notification_id_{1};
    std::unordered_map<std::uint64_t, ActiveNotification> active_;
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> caller_subs_;
    std::unordered_map<std::uint64_t, std::uint64_t> sub_to_caller_;
    std::deque<HistoryItem> history_;

    bool dnd_enabled_{false};
    bool shell_registered_{false};
    std::uint64_t dnd_get_req_id_{0};
    std::uint64_t dnd_sub_id_{0};
    std::uint64_t shell_actions_sub_id_{0};

    std::unique_ptr<NotifyDesktopWindow> desktop_notify_;
    std::unordered_map<std::uint64_t, std::unique_ptr<NotifyToastWindow>> active_toasts_;
};

} // namespace prism::portal
