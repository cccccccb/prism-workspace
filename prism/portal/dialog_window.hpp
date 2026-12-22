#pragma once

#include "dialog_model.hpp"
#include "portal_types.hpp"

#include "prism/contracts/events.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/protocols/dialog.hpp"
#include "prism/sdk/client_application.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <poll.h>
#include <string>
#include <vector>

namespace prism::portal {

class DialogWindow {
public:
    using CompletionCallback = std::function<void(DialogCompletion)>;

    DialogWindow(std::uint64_t dispatch_id, const proto::dialog::DispatchEvent &event,
                 std::shared_ptr<const ir::CompiledPackageIR> ir, const PortalWindowConfig &config,
                 CompletionCallback on_complete);
    ~DialogWindow();

    DialogWindow(const DialogWindow &) = delete;
    DialogWindow &operator=(const DialogWindow &) = delete;

    bool Open();
    void Close() noexcept;
    void CollectWakeFds(std::vector<pollfd> &out) const;
    bool Pump();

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
    void Finish(bool dismissed, std::string action_id = {});
    void TriggerDefaultAction();
    void TriggerEscapeDismiss();

    void HandleActivation(const runtime::Activation &activation);
    void HandleTextEdit(const runtime::TextEdit &edit);
    bool HandleKey(const contracts::KeyEvent &key);
    bool HandleCloseRequested();
    void DispatchTypedAction(const lumen::TypedActionEvent &event);

    std::uint64_t dispatch_id_{0};
    proto::dialog::DispatchEvent event_;
    std::shared_ptr<const ir::CompiledPackageIR> ir_;
    PortalWindowConfig config_;
    CompletionCallback on_complete_;

    DialogModel model_;
    lumen::LumenSession session_;
    std::unique_ptr<sdk::ClientApplication> app_;

    bool opened_{false};
    bool finished_{false};
    bool ui_dirty_{false};
    bool force_rebuild_{false};
    lumen::BatchDelta pending_delta_{};
};

} // namespace prism::portal
