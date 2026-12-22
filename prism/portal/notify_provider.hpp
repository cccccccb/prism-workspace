#pragma once

#include "notify_windows.hpp"

#include "prism/protocols/notify.hpp"
#include "prism/svc/service_provider.hpp"

#include <cstdint>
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

    NotifyProvider(svc::ServiceProviderHost &host,
                   std::shared_ptr<const ir::CompiledPackageIR> desktop_ir,
                   std::shared_ptr<const ir::CompiledPackageIR> toast_ir,
                   WindowConfigBuilder build_win_cfg);
    ~NotifyProvider() override;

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

    svc::ServiceProviderHost &host_;
    std::shared_ptr<const ir::CompiledPackageIR> toast_ir_;
    WindowConfigBuilder build_win_cfg_;

    std::uint64_t next_notification_id_{1};
    std::unordered_map<std::uint64_t, ActiveNotification> active_;
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> caller_subs_;
    std::unordered_map<std::uint64_t, std::uint64_t> sub_to_caller_;

    std::unique_ptr<NotifyDesktopWindow> desktop_notify_;
    std::unordered_map<std::uint64_t, std::unique_ptr<NotifyToastWindow>> active_toasts_;
};

} // namespace prism::portal
