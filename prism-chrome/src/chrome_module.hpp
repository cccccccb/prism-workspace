#pragma once

#include "chrome_contract.hpp"
#include "chrome_types.hpp"

#include "prism/app/app_visuals.hpp"
#include "prism/app/message_bus.hpp"
#include "prism/contracts/app_control.h"
#include "prism/contracts/layout_template.hpp"
#include "prism/protocols/apps.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::chrome {

class ChromeModule {
public:
    explicit ChromeModule(const PrismHostApiV1 *host);

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args);
    void LayoutState(const PrismLayoutStateV1 &state);
    void Tick(std::uint64_t monotonic_ns);
    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);
    void OnDecorationAction(std::uint64_t node_id, std::string_view action, std::uint32_t serial,
                            double local_x, double local_y, double local_w, double local_h);
    void OnDecorationClosed(std::uint64_t node_id);

private:
    using ActionHandler = void (ChromeModule::*)(std::span<const PrismValueV1>);

    struct AppsListReceiver {
        ChromeModule *self{nullptr};
        void operator()(const app::ServiceResult<proto::apps::ListInstalledReply> &reply) const;
    };

    void LoadTemplates();
    void PublishTemplates();
    void PublishOverlay();
    void SyncDecorationSlots(TrackedWindow &win, bool force_all);
    void PushDecorationString(std::uint64_t node_id, HeaderSlot slot, std::string_view value);
    void PushDecorationBool(std::uint64_t node_id, HeaderSlot slot, bool value);
    void OpenPopoverFor(std::uint64_t node_id, const PrismLogicalRectV1 &anchor_global);
    void ClosePopover();
    void SendWorkspaceCommand(std::uint32_t op, std::uint64_t node_id = 0U, std::int32_t delta = 0,
                              std::string_view preset_id = {});

    void HandleDismissPopover(std::span<const PrismValueV1> args);
    void HandlePreviewSlot(std::span<const PrismValueV1> args);
    void HandleClearPreview(std::span<const PrismValueV1> args);
    void HandleApplySlot(std::span<const PrismValueV1> args);
    void HandleFlipAxis(std::span<const PrismValueV1> args);
    void HandleEqualize(std::span<const PrismValueV1> args);
    void HandleExitFullscreen(std::span<const PrismValueV1> args);
    void HandleCloseFullscreen(std::span<const PrismValueV1> args);

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    app::MessageBus bus_;
    app::CallGuard apps_call_;
    app::AppVisualResolver visuals_;

    contracts::LayoutTemplateCatalog catalog_;
    std::vector<OwnedTemplateRow> template_rows_;
    std::map<std::uint64_t, TrackedWindow> tracked_windows_;

    PrismLogicalRectV1 output_bounds_{0.0, 0.0, 1920.0, 1080.0};
    PrismLogicalRectV1 work_area_{14.0, 66.0, 1892.0, 932.0};

    bool popover_open_{false};
    std::uint64_t popover_node_id_{0U};
    double popover_x_{0.0};
    double popover_y_{0.0};
    double popover_w_{356.0};
    double popover_h_{198.0};
    std::string popover_title_;

    bool ghost_visible_{false};
    PrismLogicalRectV1 ghost_rect_{};

    std::uint64_t pending_hover_node_{0U};
    std::uint64_t hover_due_ns_{0U};
    PrismLogicalRectV1 pending_hover_anchor_{};

    bool fullscreen_bar_visible_{false};
    std::uint64_t fullscreen_node_id_{0U};
    std::string fullscreen_title_;
    std::string fullscreen_icon_{"layers"};
};

} // namespace prism::chrome
