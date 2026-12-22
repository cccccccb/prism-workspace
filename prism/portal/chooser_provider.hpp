#pragma once

#include "file_chooser_window.hpp"
#include "sidebar_provider.hpp"

#include "prism/protocols/file_chooser.hpp"
#include "prism/svc/service_provider.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <poll.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace prism::portal {

class FileChooserProvider final : public svc::IServiceProviderHandler {
public:
    using WindowConfigBuilder = std::function<PortalWindowConfig()>;

    FileChooserProvider(svc::ServiceClientConnection &conn, SidebarRegistry &sidebar,
                        std::shared_ptr<const ir::CompiledPackageIR> ir,
                        WindowConfigBuilder build_win_cfg);

    void HandleCall(const svc::ProviderCallContext &ctx) override;
    void HandleCancel(std::uint64_t proxy_req_id) override;
    void OnCallerDisconnected(const svc::CallerContext &caller) override;

    bool HandleServiceReply(const svc::Frame &frame);
    void CollectWakeFds(std::vector<pollfd> &out) const;
    void OnSidebarUpdated();
    void PumpWindows();
    void ReapFinished();
    void ClearAll();

    bool HasActiveWindows() const noexcept
    {
        return !active_windows_.empty();
    }

private:
    struct PendingChooser {
        std::uint64_t proxy_req_id{0};
        svc::CallerContext caller;
        proto::file_chooser::Mode mode{proto::file_chooser::Mode::OpenFile};
        std::string parent_window;
        std::uint32_t max_items{1};
        bool request_write{false};
        std::size_t pending_mints{0};
        std::filesystem::path last_selected;
        std::vector<proto::file_chooser::GrantedFileItem> minted_items;
    };

    struct PendingMint {
        std::uint64_t proxy_req_id{0};
        std::filesystem::path target_path;
    };

    void HandleOpen(const svc::ProviderCallContext &ctx);
    void HandleCancelMethod(const svc::ProviderCallContext &ctx);
    void HandleWindowCompletion(FileChooserCompletion completion);
    void FinishMinting(std::uint64_t proxy_req_id);

    std::size_t CountPendingForCaller(std::uint64_t caller_client_id) const noexcept;
    bool HasPendingParentWindow(std::string_view parent_window) const noexcept;
    void RememberLastDir(const std::string &app_id, const std::filesystem::path &selected,
                         bool is_directory);
    void ReplyOpenDto(std::uint64_t proxy_req_id, const proto::file_chooser::OpenReply &reply);
    void ReplyOpenError(std::uint64_t proxy_req_id, svc::Status status, std::string_view message);

    svc::ServiceClientConnection &conn_;
    SidebarRegistry &sidebar_;
    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    WindowConfigBuilder build_win_cfg_;

    std::unordered_map<std::uint64_t, PendingChooser> pending_;
    std::unordered_map<std::uint64_t, std::unique_ptr<FileChooserWindow>> active_windows_;
    std::unordered_map<std::uint64_t, PendingMint> pending_mints_;
    std::unordered_map<std::string, std::string> last_dir_by_app_;
};

} // namespace prism::portal
