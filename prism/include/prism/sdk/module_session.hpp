#pragma once
#include "prism/contracts/launch.hpp"
#include "prism/contracts/surface_anchor.hpp"
#include "prism/contracts/theme.hpp"
#include "prism/launch/module.hpp"
#include "prism/runtime/control_value.hpp"
#include "prism/runtime/property.hpp"
#include "prism/runtime/task_scheduler.hpp"
#include "prism/sdk/layout_control_bridge.hpp"
#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace prism::lumen {
class LumenSession;
struct TypedActionEvent;
struct BatchDelta;
} // namespace prism::lumen

namespace prism::sdk {
using DecorationSlotValue = std::variant<std::monostate, double, bool, std::string, std::uint32_t>;
} // namespace prism::sdk

namespace prism::svc {
struct Frame;
} // namespace prism::svc

namespace prism::sdk {
struct ModuleSessionLimits {
    std::size_t outstanding{16};
    std::size_t input_bytes{64 * 1024};
    std::size_t result_bytes{8 * 1024 * 1024};
    std::size_t queued_input_bytes{1024 * 1024}; // May be lowered, never raised above 1 MiB.
    std::size_t completions_per_turn{8};
    std::chrono::microseconds dispatch_budget{2000};
    std::chrono::milliseconds entry_budget{20};
};

struct ModuleWorkState;
struct ModuleServiceState;

// Owner-thread lifecycle adapter. CPU work shares the Host scheduler and never
// receives an instance, graphics object or protocol connection.
class ModuleSession {
public:
    using BindingSink = std::function<bool(std::string_view, runtime::PropertyValue)>;
    using SubscribeSink = std::function<std::uint64_t()>;
    using LaunchSink = std::function<std::uint64_t(std::string_view)>;
    using ColorSchemeSink = std::function<std::uint64_t(std::string_view)>;
    using LayoutSubscribeSink = std::function<std::uint64_t(bool)>;
    using ControlSink = LayoutControlBridge::Send;
    using ThemeSink = std::function<std::uint64_t(std::string_view)>;
    using PopupToggleSink = std::function<bool(std::string_view)>;
    using PopupOpenAtSink = std::function<bool(std::string_view, double, double)>;
    using ParentWindowExportSink = std::function<std::string()>;
    using WorkspaceCommandSink = std::function<bool(const contracts::WorkspaceCommand &)>;
    using DecorationAttachSink = std::function<bool(std::uint64_t)>;
    using DecorationDetachSink = std::function<bool(std::uint64_t)>;
    using DecorationSlotSink =
        std::function<bool(std::uint64_t, std::string_view, DecorationSlotValue)>;
    using DecorationStartMoveSink = std::function<bool(std::uint64_t, std::uint32_t)>;
    using SurfaceAnchorBindingsSink =
        std::function<bool(std::vector<contracts::SurfaceAnchorBinding>)>;
    ModuleSession(const std::filesystem::path &module, std::string app_id, std::uint64_t instance,
                  BindingSink bindings, LaunchSink launch = {}, SubscribeSink subscribe = {},
                  ThemeSink themes = {}, ColorSchemeSink schemes = {},
                  std::shared_ptr<runtime::TaskScheduler> scheduler = {},
                  ModuleSessionLimits limits = {}, std::filesystem::path assets_root = {},
                  LayoutSubscribeSink layout_subscribe = {}, ControlSink control = {});
    ~ModuleSession();
    ModuleSession(const ModuleSession &) = delete;
    ModuleSession &operator=(const ModuleSession &) = delete;
    bool Start();
    void Action(std::string_view action);
    void AttachLumenSession(lumen::LumenSession *session,
                            std::function<void(const lumen::BatchDelta &)> on_batch = {});
    void SetPopupToggleSink(PopupToggleSink sink);
    void SetPopupOpenAtSink(PopupOpenAtSink sink);
    void SetParentWindowExportSink(ParentWindowExportSink sink);
    void SetWorkspaceCommandSink(WorkspaceCommandSink sink);
    void SetDecorationSinks(DecorationAttachSink attach, DecorationDetachSink detach,
                            DecorationSlotSink set_slot, DecorationStartMoveSink start_move);
    void SetSurfaceAnchorBindingsSink(SurfaceAnchorBindingsSink sink);
    void DeliverTypedAction(const lumen::TypedActionEvent &event);
    void DeliverDecorationAction(std::uint64_t node_id, std::string_view action,
                                 std::uint32_t serial, double local_x, double local_y,
                                 double local_w, double local_h);
    void DeliverDecorationClosed(std::uint64_t node_id);
    bool ConnectServiceBus(std::vector<std::string> capabilities, bool privileged = false,
                           const std::filesystem::path &socket_path = {});
    int ServiceFd() const noexcept;
    void PumpServices();
    void HandleServiceReplyFrame(const svc::Frame &frame);
    void HandleServiceEventFrame(const svc::Frame &frame);
    bool RequestClose();
    // Deferred completion only. Never consume inside a module close callback.
    std::optional<bool> ConsumeCloseDecision() noexcept;
    void TextEdit(std::string_view action, std::string_view text);
    void ControlValue(const runtime::ControlEdit &edit);
    void Tick(std::uint64_t now_ns);
    // Negative maximum means infinite; only an explicitly scheduled one-shot
    // tick shortens that wait. Merely defining on_tick does not create a timer.
    int TimeoutMs(std::uint64_t now_ns, int maximum_ms) const;
    void Deliver(const contracts::LaunchEvent &event);
    void Deliver(const contracts::InstanceUpdate &event);
    void Deliver(const contracts::ThemeEvent &event);
    void Gesture(const contracts::GestureEvent &event);
    void Deliver(const contracts::LayoutStateEvent &event);
    void Deliver(const contracts::LayoutControlResult &event);
    void Disconnected();
    int WorkCompletionFd() const noexcept;
    // Checks the cooperative budget between indivisible module callbacks.
    std::size_t DispatchWork();
    bool WorkPending() const noexcept;
    // Permanently rejects Host API calls, cancels and joins this channel only.
    void StopWork() noexcept;
    const std::string &StartDiagnostic() const noexcept;
    std::uint64_t LoadDurationNs() const noexcept;
    std::uint64_t CreateDurationNs() const noexcept;

    bool BackendReady() const
    {
        return OnOwnerThread() && !closed_ && ready_;
    }

private:
    static int32_t SetBinding(void *, PrismStringViewV1, PrismValueV1) noexcept;
    static int32_t Ready(void *) noexcept;
    static uint64_t Launch(void *, PrismStringViewV1) noexcept;
    static uint64_t Subscribe(void *) noexcept;
    static uint64_t SelectTheme(void *, PrismStringViewV1) noexcept;
    static uint64_t SelectColorScheme(void *, PrismStringViewV1) noexcept;
    static int32_t Schedule(void *, uint64_t) noexcept;
    static int32_t SubmitWork(void *, const PrismWorkRequestV1 *) noexcept;
    static int32_t CancelWork(void *, uint64_t) noexcept;
    static uint64_t SubscribeLayout(void *, uint32_t enabled) noexcept;
    static int32_t ControlGesture(void *, const PrismLayoutCommandV1 *) noexcept;
    static int32_t TogglePopup(void *, PrismStringViewV1) noexcept;
    static int32_t OpenPopupAt(void *, PrismStringViewV1, double, double) noexcept;
    static size_t ExportParentWindow(void *, char *, size_t) noexcept;
    static int32_t SubmitWorkspaceCommand(void *, const PrismWorkspaceCommandV1 *) noexcept;
    static int32_t CompleteClose(void *, uint64_t request_id, uint32_t decision) noexcept;
    static int32_t BindContract(void *, const PrismContractSchemaV1 *) noexcept;
    static int32_t BeginStateBatch(void *) noexcept;
    static int32_t CommitStateBatch(void *) noexcept;
    static int32_t SetSlotScalar(void *, uint32_t local_slot, PrismValueV1) noexcept;
    static int32_t SetSlotList(void *, uint32_t local_slot, const PrismListSliceV1 *) noexcept;
    static int32_t PatchSlotList(void *, uint32_t local_slot, const PrismListDeltaV1 *) noexcept;
    static int32_t AttachDecoration(void *, uint64_t node_id) noexcept;
    static int32_t DetachDecoration(void *, uint64_t node_id) noexcept;
    static int32_t SetDecorationSlot(void *, uint64_t node_id, PrismStringViewV1 slot_name,
                                     PrismValueV1 value) noexcept;
    static int32_t StartDecorationMove(void *, uint64_t node_id, uint32_t serial) noexcept;
    static int32_t SetSurfaceAnchorBindings(void *, const PrismSurfaceAnchorBindingV1 *bindings,
                                            size_t count) noexcept;
    static uint64_t InvokeService(void *, const PrismServiceCallV1 *) noexcept;
    static int32_t CancelServiceCall(void *, uint64_t request_id) noexcept;
    static uint64_t SubscribeService(void *, uint32_t service_id, uint32_t topic_id,
                                     PrismServiceBytesV1 filter) noexcept;
    static int32_t UnsubscribeService(void *, uint64_t subscription_id) noexcept;
    void ShutdownServiceBus() noexcept;
    void DispatchControlResults();
    void DisconnectControl();
    bool OnOwnerThread() const noexcept;
    void DestroyInstance() noexcept;
    const std::thread::id owner_thread_{std::this_thread::get_id()};
    launch::AppModule module_;
    std::string app_id_;
    std::string assets_root_;
    std::uint64_t instance_id_;
    BindingSink bindings_;
    LaunchSink launch_;
    SubscribeSink subscribe_;
    ThemeSink themes_;
    ColorSchemeSink schemes_;
    LayoutSubscribeSink layout_subscribe_;
    LayoutControlBridge controls_;
    std::uint64_t layout_subscription_{};
    bool control_disconnected_{};
    std::map<std::uint64_t, std::string> theme_requests_;
    std::uint64_t subscription_{};

    struct PendingLaunch {
        std::string app_id;
        contracts::InstanceId instance;
        std::uint32_t pid{};
        bool failed{};
    };

    std::map<std::uint64_t, PendingLaunch> launches_;
    PrismHostApiV1 host_;
    void *instance_{};
    std::optional<std::uint64_t> tick_due_;
    bool ready_{};
    bool started_{};
    bool closed_{};
    std::uint64_t next_close_id_{1};
    std::optional<std::uint64_t> pending_close_;
    std::optional<bool> close_decision_;
    bool close_callback_active_{};
    bool close_accepted_{};
    ModuleSessionLimits limits_;
    std::unique_ptr<ModuleWorkState> work_;
    std::unique_ptr<ModuleServiceState> service_;
    std::string start_diagnostic_;
    std::uint64_t create_duration_ns_{};
    lumen::LumenSession *lumen_session_{};
    std::function<void(const lumen::BatchDelta &)> lumen_batch_sink_;
    PopupToggleSink popup_toggle_sink_;
    PopupOpenAtSink popup_open_at_sink_;
    ParentWindowExportSink parent_window_export_sink_;
    WorkspaceCommandSink workspace_command_sink_;
    DecorationAttachSink decoration_attach_sink_;
    DecorationDetachSink decoration_detach_sink_;
    DecorationSlotSink decoration_slot_sink_;
    DecorationStartMoveSink decoration_start_move_sink_;
    SurfaceAnchorBindingsSink surface_anchor_bindings_sink_;
};

std::uint64_t MonotonicNs();
} // namespace prism::sdk
