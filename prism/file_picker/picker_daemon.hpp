#pragma once

#include "picker_window.hpp"
#include "sidebar_provider.hpp"

#include "prism/protocols/file_chooser.hpp"
#include "prism/svc/transport.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>

namespace prism::file_picker {

struct PickerDaemonConfig {
    std::string wayland_display;
    std::filesystem::path prismd_socket;
    std::filesystem::path pir_path;
    std::filesystem::path prism_source_path;
    std::filesystem::path sidebar_config_path;
    std::filesystem::path themes_root;
    std::string theme_id{"glass"};
    std::string color_scheme{"dark"};
    std::string font_path{}; // Empty auto-resolves via OS font catalog (Fontconfig).
};

class PickerDaemon {
public:
    explicit PickerDaemon(PickerDaemonConfig config);
    ~PickerDaemon();

    PickerDaemon(const PickerDaemon &) = delete;
    PickerDaemon &operator=(const PickerDaemon &) = delete;

    bool Initialize();
    int Run();
    void Stop() noexcept;

private:
    bool LoadCompiledUi();
    bool ConnectAndRegister();
    contracts::ThemeSnapshot ResolveActiveTheme() const;

    void OnServiceReply(const svc::Frame &frame);
    void OnServiceEvent(const svc::Frame &frame);
    void HandleOpenRequest(const proto::file_chooser::DispatchEvent &event);
    void HandleCancelRequest(std::uint64_t dispatch_id);
    void HandleWindowCompletion(PickerCompletion completion);
    void ReapFinishedWindows();

    PickerDaemonConfig config_;
    SidebarRegistry sidebar_registry_;
    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    svc::ServiceClientConnection client_;
    std::uint64_t register_req_id_{0};
    std::uint64_t subscribe_req_id_{0};
    bool registered_{false};
    bool subscribed_{false};
    std::atomic<bool> running_{false};

    std::unordered_map<std::uint64_t, std::unique_ptr<PickerWindow>> active_windows_;
};

} // namespace prism::file_picker
