#pragma once

#include "dialog_window.hpp"
#include "file_chooser_window.hpp"
#include "notify_windows.hpp"
#include "sidebar_provider.hpp"

#include "prism/protocols/dialog.hpp"
#include "prism/protocols/file_chooser.hpp"
#include "prism/protocols/notify.hpp"
#include "prism/svc/transport.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>

namespace prism::portal {

struct PortalDaemonConfig {
    std::string wayland_display;
    std::filesystem::path prismd_socket;
    std::filesystem::path chooser_pir_path;
    std::filesystem::path chooser_prism_source_path;
    std::filesystem::path dialog_pir_path;
    std::filesystem::path dialog_prism_source_path;
    std::filesystem::path notify_desktop_pir_path;
    std::filesystem::path notify_desktop_prism_source_path;
    std::filesystem::path notify_toast_pir_path;
    std::filesystem::path notify_toast_prism_source_path;
    std::filesystem::path sidebar_config_path;
    std::filesystem::path themes_root;
    std::string theme_id{"glass"};
    std::string color_scheme{"dark"};
    std::string font_path{}; // Empty auto-resolves via OS font catalog (Fontconfig).
};

class PortalDaemon {
public:
    explicit PortalDaemon(PortalDaemonConfig config);
    ~PortalDaemon();

    PortalDaemon(const PortalDaemon &) = delete;
    PortalDaemon &operator=(const PortalDaemon &) = delete;

    bool Initialize();
    int Run();
    void Stop() noexcept;

private:
    bool LoadCompiledUi();
    bool ConnectAndRegister();
    contracts::ThemeSnapshot ResolveActiveTheme() const;

    void OnServiceReply(const svc::Frame &frame);
    void OnServiceEvent(const svc::Frame &frame);
    void HandleFileChooserEvent(const svc::Frame &frame);
    void HandleDialogEvent(const svc::Frame &frame);
    void HandleNotifyEvent(const svc::Frame &frame);
    void HandleChooserOpenRequest(const proto::file_chooser::DispatchEvent &event);
    void HandleChooserCancelRequest(std::uint64_t dispatch_id);
    void HandleChooserCompletion(FileChooserCompletion completion);
    void HandleDialogShowRequest(const proto::dialog::DispatchEvent &event);
    void HandleDialogCancelRequest(std::uint64_t dispatch_id);
    void HandleDialogCompletion(DialogCompletion completion);
    void HandleNotifySendRequest(const proto::notify::DispatchEvent &event);
    void HandleNotifyCloseRequest(std::uint64_t notification_id);
    void HandleNotifyReport(NotifyReport report);
    void PumpActiveWindows();
    void ReapFinishedWindows();

    PortalDaemonConfig config_;
    SidebarRegistry sidebar_registry_;
    std::shared_ptr<const ir::CompiledPackageIR> chooser_ir_;
    std::shared_ptr<const ir::CompiledPackageIR> dialog_ir_;
    std::shared_ptr<const ir::CompiledPackageIR> notify_desktop_ir_;
    std::shared_ptr<const ir::CompiledPackageIR> notify_toast_ir_;
    svc::ServiceClientConnection client_;
    std::uint64_t chooser_register_req_id_{0};
    std::uint64_t chooser_subscribe_req_id_{0};
    std::uint64_t dialog_register_req_id_{0};
    std::uint64_t dialog_subscribe_req_id_{0};
    std::uint64_t notify_register_req_id_{0};
    std::uint64_t notify_subscribe_req_id_{0};
    std::atomic<bool> running_{false};

    std::unordered_map<std::uint64_t, std::unique_ptr<FileChooserWindow>> active_choosers_;
    std::unordered_map<std::uint64_t, std::unique_ptr<DialogWindow>> active_dialogs_;
    std::unique_ptr<NotifyDesktopWindow> desktop_notify_;
    std::unordered_map<std::uint64_t, std::unique_ptr<NotifyToastWindow>> active_toasts_;
};

} // namespace prism::portal
