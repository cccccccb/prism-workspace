#pragma once

#include "chooser_provider.hpp"
#include "dialog_provider.hpp"
#include "notify_provider.hpp"
#include "sidebar_provider.hpp"

#include "prism/svc/service_provider.hpp"
#include "prism/svc/transport.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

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
    PortalWindowConfig BuildWindowConfig() const;

    void OnServiceReply(const svc::Frame &frame);
    void OnServiceEvent(const svc::Frame &frame);
    void ClearAllProviders();

    PortalDaemonConfig config_;
    SidebarRegistry sidebar_registry_;
    std::shared_ptr<const ir::CompiledPackageIR> chooser_ir_;
    std::shared_ptr<const ir::CompiledPackageIR> dialog_ir_;
    std::shared_ptr<const ir::CompiledPackageIR> notify_desktop_ir_;
    std::shared_ptr<const ir::CompiledPackageIR> notify_toast_ir_;

    svc::ServiceClientConnection client_;
    svc::ServiceProviderHost provider_host_;
    std::unique_ptr<FileChooserProvider> chooser_provider_;
    std::unique_ptr<DialogProvider> dialog_provider_;
    std::unique_ptr<NotifyProvider> notify_provider_;

    std::uint64_t chooser_register_req_id_{0};
    std::uint64_t dialog_register_req_id_{0};
    std::uint64_t notify_register_req_id_{0};
    std::atomic<bool> running_{false};
};

} // namespace prism::portal
