#pragma once

#include "picker_model.hpp"

#include "prism/contracts/events.hpp"
#include "prism/contracts/theme.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/protocols/file_chooser.hpp"
#include "prism/sdk/client_application.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <poll.h>
#include <string>
#include <string_view>
#include <vector>

namespace prism::file_picker {

struct PickerWindowConfig {
    std::string wayland_display;
    std::string font_path{}; // Empty auto-resolves via OS font catalog (Fontconfig).
    contracts::ThemeSnapshot theme;
};

struct PickerCompletion {
    std::uint64_t dispatch_id{0};
    bool accepted{false};
    std::vector<std::string> selected_paths;
};

class PickerWindow {
public:
    using CompletionCallback = std::function<void(PickerCompletion)>;

    PickerWindow(std::uint64_t dispatch_id, const proto::file_chooser::DispatchEvent &event,
                 SidebarRegistry &sidebar, std::shared_ptr<const ir::CompiledPackageIR> ir,
                 const PickerWindowConfig &config, CompletionCallback on_complete);
    ~PickerWindow();

    PickerWindow(const PickerWindow &) = delete;
    PickerWindow &operator=(const PickerWindow &) = delete;

    bool Open();
    void Close() noexcept;
    void CollectWakeFds(std::vector<pollfd> &out) const;
    bool Pump();
    void OnSidebarUpdated();

    bool Finished() const noexcept
    {
        return finished_;
    }

    std::uint64_t DispatchId() const noexcept
    {
        return dispatch_id_;
    }

private:
    void BindLumenSchema();
    void SyncModelToSession();
    void FlushUi();
    void Finish(bool accepted);

    void HandleActivation(const runtime::Activation &activation);
    void HandleTextEdit(const runtime::TextEdit &edit);
    bool HandleKey(const contracts::KeyEvent &key);
    bool HandleCloseRequested();
    void DispatchTypedAction(const lumen::TypedActionEvent &event);

    std::uint64_t dispatch_id_{0};
    proto::file_chooser::DispatchEvent event_;
    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    PickerWindowConfig config_;
    CompletionCallback on_complete_;

    PickerModel model_;
    lumen::LumenSession session_;
    std::unique_ptr<sdk::ClientApplication> app_;

    bool opened_{false};
    bool finished_{false};
    bool ui_dirty_{false};
    bool force_rebuild_{false};
    lumen::BatchDelta pending_delta_{};

    std::int64_t last_clicked_entry_{0};
    std::chrono::steady_clock::time_point last_click_time_{};
    bool ctrl_held_{false};
};

} // namespace prism::file_picker
