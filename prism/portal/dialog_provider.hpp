#pragma once

#include "dialog_window.hpp"

#include "prism/protocols/dialog.hpp"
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

class DialogProvider final : public svc::IServiceProviderHandler {
public:
    using WindowConfigBuilder = std::function<PortalWindowConfig()>;

    DialogProvider(svc::ServiceClientConnection &conn,
                   std::shared_ptr<const ir::CompiledPackageIR> ir,
                   WindowConfigBuilder build_win_cfg);

    void HandleCall(const svc::ProviderCallContext &ctx) override;
    void HandleCancel(std::uint64_t proxy_req_id) override;
    void OnCallerDisconnected(const svc::CallerContext &caller) override;

    void CollectWakeFds(std::vector<pollfd> &out) const;
    void PumpWindows();
    void ReapFinished();
    void ClearAll();

    bool HasActiveWindows() const noexcept
    {
        return !active_windows_.empty();
    }

private:
    struct PendingDialog {
        std::uint64_t proxy_req_id{0};
        std::uint64_t caller_client_id{0};
        std::uint64_t caller_req_id{0};
        std::string parent_window;
        std::set<std::string> allowed_actions;
        std::set<std::string> allowed_text_fields;
        std::set<std::string> allowed_checkbox_fields;
    };

    struct QuotaCheck {
        std::size_t client_count{0};
        bool parent_busy{false};
    };

    void HandleShow(const svc::ProviderCallContext &ctx);
    void HandleCancelMethod(const svc::ProviderCallContext &ctx);
    void HandleWindowCompletion(DialogCompletion completion);

    QuotaCheck CheckQuota(std::uint64_t caller_client_id,
                          std::string_view parent_window) const noexcept;
    void ReplyShowError(std::uint64_t proxy_req_id, svc::Status status, std::string_view message);

    svc::ServiceClientConnection &conn_;
    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    WindowConfigBuilder build_win_cfg_;

    std::unordered_map<std::uint64_t, PendingDialog> pending_;
    std::unordered_map<std::uint64_t, std::unique_ptr<DialogWindow>> active_windows_;
};

} // namespace prism::portal
