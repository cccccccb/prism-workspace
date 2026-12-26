#pragma once

#include "prism/contracts/events.hpp"
#include "prism/contracts/layer_surface.hpp"
#include "prism/contracts/surface_anchor.hpp"
#include "prism/contracts/surface_effect.hpp"
#include "prism/platform/presentation.hpp"
#include "prism/platform/surface_effect_capabilities.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <poll.h>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include <wayland-client.h>

struct wl_display;
struct wl_registry;
struct wl_compositor;
struct wl_shm;
struct wl_seat;
struct wl_pointer;
struct wl_keyboard;
struct wl_touch;
struct wl_surface;
struct wl_callback;
struct wp_presentation;
struct wp_presentation_feedback;
struct xdg_wm_base;
struct xdg_surface;
struct xdg_toplevel;
struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;
struct xdg_wm_dialog_v1;
struct xdg_dialog_v1;
struct zxdg_exporter_v2;
struct zxdg_exported_v2;
struct zxdg_importer_v2;
struct zxdg_imported_v2;
struct prism_surface_effect_manager_v1;
struct prism_surface_effect_v1;
struct prism_surface_anchor_manager_v1;
struct prism_surface_anchor_v1;
struct prism_window_decoration_manager_v1;
struct xkb_context;
struct xkb_state;

namespace prism::platform {
class WaylandPopup;
class WaylandDialog;
class WaylandDecoration;

enum class SubmitResult { None, State, Pixels, Failed, Deferred, AwaitFrame };

struct SubmitRequest {
    wl_display *display{};
    wl_surface *surface{};
    int width{}, height{};
    bool allow_pixels{}, force_pixels{};
};

struct SubmitStats {
    std::uint64_t none{}, state_commits{}, pixel_commits{}, failures{};
};

struct WaylandOpenOptions {
    // The descriptor is polled, never consumed. Its owner must keep it open
    // until Open returns. A readable or broken descriptor cancels startup.
    int cancel_fd{-1};
    std::chrono::steady_clock::time_point deadline{std::chrono::steady_clock::time_point::max()};
    // Optional cross-client dialog role (used by trusted system dialogs such as
    // prism-portal). foreign_parent_handle accepts "wayland:<token>" or a raw token.
    bool dialog_mode{false};
    bool dialog_modal{false};
    std::string foreign_parent_handle;
    // Optional wlr-layer-shell surface configuration (mutually exclusive with xdg_toplevel).
    std::optional<contracts::LayerSurfaceConfig> layer_surface;
};

// A single xdg-shell toplevel. It owns Wayland objects and temporary SHM
// buffers; the DSL and renderer do not depend on these implementation types.
// Its owner must keep it alive until Pump and every callback have returned.
class WaylandWindow {
public:
    WaylandWindow();
    ~WaylandWindow();
    WaylandWindow(const WaylandWindow &) = delete;
    WaylandWindow &operator=(const WaylandWindow &) = delete;

    bool Open(const std::string &socket_name, const std::string &app_id, const std::string &title,
              int preferred_width, int preferred_height);
    bool Open(const std::string &socket_name, const std::string &app_id, const std::string &title,
              int preferred_width, int preferred_height, WaylandOpenOptions options);

    void SetEventHandler(std::function<void(const contracts::WindowEvent &)> handler)
    {
        event_handler_ = std::move(handler);
    }

    void SetPaintHandler(std::function<void(void *, int, int, int)> handler)
    {
        paint_handler_ = std::move(handler);
    }

    // Backend leases must release borrowed native resources before proxies or
    // the connection disappear. Runs once, including on destruction. It must
    // not throw or call any Wayland owner Close/Open/Pump/destructor. Only
    // release GPU/WSI resources here.
    void SetBeforeCloseHandler(std::function<void()> handler)
    {
        before_close_handler_ = std::move(handler);
    }

    void SetPresentationHandler(std::function<void(const PixelPresentation &)> handler)
    {
        presentation_handler_ = std::move(handler);
    }

    // Prepare Pixels renders an uncommitted WSI buffer; only commit_pixels
    // swaps it, after the window requests its frame/presentation objects.
    // Deferred preserves the request and yields one owner turn without a
    // commit or observer notification. Use it for bounded work that can make
    // progress next turn. AwaitFrame waits for a caller wake FD or Wayland
    // event without polling; a pending configure State may still commit while
    // the pixel request remains active. None means no currently ready work.
    // State and None never request frame/presentation objects. Failed is
    // terminal: callbacks must release external WSI resources before returning
    // failure, then the window destroys its surface to discard pending state.
    void SetSubmitHandlers(std::function<SubmitResult(const SubmitRequest &)> prepare,
                           std::function<bool()> commit_pixels,
                           std::function<void(SubmitResult)> on_submitted = {})
    {
        prepare_submit_ = std::move(prepare);
        commit_pixels_ = std::move(commit_pixels);
        on_submitted_ = std::move(on_submitted);
    }

    void RequestRedraw(bool deferred = false);
    void RequestUpdate(bool deferred = false);
    // External descriptors only wake this pump. Read/cancel of the Wayland
    // read intention always precedes returning their revents to the caller.
    bool Pump(int timeout_ms, std::span<pollfd> wake_fds = {});
    void RequestMaximize();
    void UpdateLayerSurface(const contracts::LayerSurfaceConfig &config);
    void SetSurfaceEffects(std::span<const contracts::SurfaceEffectRegion> regions);
    WaylandSurfaceEffectCapabilities SurfaceEffectCapabilities() const noexcept;
    void SetSurfaceAnchors(std::span<const contracts::ResolvedSurfaceAnchor> anchors);
    void SetInputRegions(std::span<const contracts::SurfaceInputRegion> regions);
    void Close();

    wl_display *Display() const noexcept
    {
        return display_;
    }

    wl_surface *Surface() const noexcept
    {
        return surface_;
    }

    bool IsConfigured() const
    {
        return configured_;
    }

    bool IsMapped() const
    {
        return mapped_;
    }

    void DeferCloseRequests()
    {
        defer_close_requests_ = true;
    }

    void AcceptCloseRequest()
    {
        close_requested_ = true;
    }

    bool IsCloseRequested() const
    {
        return close_requested_;
    }

    int ConfigureCount() const
    {
        return configure_count_;
    }

    bool HasPresentationFeedback() const
    {
        return presentation_ != nullptr;
    }

    int PresentationCount() const
    {
        return presentation_count_;
    }

    std::uint64_t WaitDurationNs() const noexcept
    {
        return wait_duration_ns_;
    }

    int DiscardedCount() const
    {
        return discarded_count_;
    }

    int FrameDoneCount() const
    {
        return frame_done_count_;
    }

    bool FrameCallbackPending() const
    {
        return frame_callback_ != nullptr;
    }

    bool SurfaceStatePending() const
    {
        return state_pending_;
    }

    SubmitStats GetSubmitStats() const
    {
        return submit_stats_;
    }

    PixelSubmissionId LastPixelSubmission() const noexcept
    {
        return last_pixel_submission_;
    }

    bool PresentationPending(PixelSubmissionId submission) const noexcept;

    int PointerEnterCount() const
    {
        return pointer_enter_count_;
    }

    int PointerButtonCount() const
    {
        return pointer_button_count_;
    }

    int KeyCount() const
    {
        return key_count_;
    }

    contracts::WindowMetrics Metrics() const
    {
        return metrics_;
    }

    const std::string &ExportedParentHandle() const noexcept
    {
        return exported_handle_;
    }

private:
    friend class WaylandPopup;
    friend class WaylandDialog;
    friend class WaylandDecoration;
    void ClosePopups(bool notify = true) noexcept;
    void CloseDialogs(bool notify = true) noexcept;
    void CloseDecorations(bool notify = true) noexcept;
    WaylandPopup *FindPopup(wl_surface *) const noexcept;
    WaylandDialog *FindDialog(wl_surface *) const noexcept;
    WaylandDecoration *FindDecoration(wl_surface *) const noexcept;
    void EmitSurfaceInput(wl_surface *, contracts::WindowEvent);
    void FlushKeyboardFocus();
    void RunBeforeClose() noexcept;
    bool defer_close_requests_{};
    struct ShmBuffer;
    static void RegistryGlobal(void *, wl_registry *, std::uint32_t, const char *, std::uint32_t);
    static void OpenSyncDone(void *, wl_callback *, std::uint32_t);
    static void EffectCapabilities(void *, prism_surface_effect_manager_v1 *, std::uint32_t);
    static void ContourCapabilities(void *, prism_surface_effect_manager_v1 *, std::uint32_t);
    static void PopupBackdropCapabilities(void *, prism_surface_effect_manager_v1 *, std::uint32_t);
    static void RegistryGlobalRemove(void *, wl_registry *, std::uint32_t);
    static void ShellPing(void *, xdg_wm_base *, std::uint32_t);
    static void SurfaceConfigure(void *, xdg_surface *, std::uint32_t);
    static void LayerConfigure(void *, zwlr_layer_surface_v1 *, std::uint32_t, std::uint32_t,
                               std::uint32_t);
    static void LayerClosed(void *, zwlr_layer_surface_v1 *);
    void ApplyConfigure(int width, int height);
    void ApplyLayerProperties(const contracts::LayerSurfaceConfig &config);
    static void ToplevelConfigure(void *, xdg_toplevel *, std::int32_t, std::int32_t, wl_array *);
    static void ToplevelClose(void *, xdg_toplevel *);
    static void ToplevelConfigureBounds(void *, xdg_toplevel *, std::int32_t, std::int32_t);
    static void ToplevelCapabilities(void *, xdg_toplevel *, wl_array *);
    static void ExportedToplevelHandle(void *, zxdg_exported_v2 *, const char *);
    static void ImportedParentDestroyed(void *, zxdg_imported_v2 *);
    bool SetupForeignAndDialogRole(const WaylandOpenOptions &options);
    static void SeatCapabilities(void *, wl_seat *, std::uint32_t);
    static void SeatName(void *, wl_seat *, const char *);
    static void PointerEnter(void *, wl_pointer *, std::uint32_t, wl_surface *, wl_fixed_t,
                             wl_fixed_t);
    static void PointerLeave(void *, wl_pointer *, std::uint32_t, wl_surface *);
    static void PointerMotion(void *, wl_pointer *, std::uint32_t, wl_fixed_t, wl_fixed_t);
    static void PointerButton(void *, wl_pointer *, std::uint32_t, std::uint32_t, std::uint32_t,
                              std::uint32_t);
    static void PointerAxis(void *, wl_pointer *, std::uint32_t, std::uint32_t, wl_fixed_t);
    static void PointerFrame(void *, wl_pointer *);
    static void PointerAxisSource(void *, wl_pointer *, std::uint32_t);
    static void PointerAxisStop(void *, wl_pointer *, std::uint32_t, std::uint32_t);
    static void PointerAxisDiscrete(void *, wl_pointer *, std::uint32_t, std::int32_t);
    static void PointerAxisValue120(void *, wl_pointer *, std::uint32_t, std::int32_t);
    static void PointerAxisRelativeDirection(void *, wl_pointer *, std::uint32_t, std::uint32_t);
    static void KeyboardKeymap(void *, wl_keyboard *, std::uint32_t, int, std::uint32_t);
    static void KeyboardEnter(void *, wl_keyboard *, std::uint32_t, wl_surface *, wl_array *);
    static void KeyboardLeave(void *, wl_keyboard *, std::uint32_t, wl_surface *);
    static void KeyboardKey(void *, wl_keyboard *, std::uint32_t, std::uint32_t, std::uint32_t,
                            std::uint32_t);
    static void KeyboardModifiers(void *, wl_keyboard *, std::uint32_t, std::uint32_t,
                                  std::uint32_t, std::uint32_t, std::uint32_t);
    static void KeyboardRepeatInfo(void *, wl_keyboard *, std::int32_t, std::int32_t);
    static void TouchDown(void *, wl_touch *, std::uint32_t, std::uint32_t, wl_surface *,
                          std::int32_t, wl_fixed_t, wl_fixed_t);
    static void TouchUp(void *, wl_touch *, std::uint32_t, std::uint32_t, std::int32_t);
    static void TouchMotion(void *, wl_touch *, std::uint32_t, std::int32_t, wl_fixed_t,
                            wl_fixed_t);
    static void TouchFrame(void *, wl_touch *);
    static void TouchCancel(void *, wl_touch *);
    static void TouchShape(void *, wl_touch *, std::int32_t, wl_fixed_t, wl_fixed_t);
    static void TouchOrientation(void *, wl_touch *, std::int32_t, wl_fixed_t);
    static void FrameDone(void *, wl_callback *, std::uint32_t);
    static void BufferRelease(void *, wl_buffer *);

    static void PresentationClock(void *, wp_presentation *, std::uint32_t);
    static void PresentationOutput(void *, struct wp_presentation_feedback *, wl_output *);
    static void PresentationDone(void *, struct wp_presentation_feedback *, std::uint32_t,
                                 std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                                 std::uint32_t, std::uint32_t);
    static void PresentationDiscarded(void *, struct wp_presentation_feedback *);
    struct wp_presentation_feedback *TrackPresentation(PixelSubmissionId);
    bool PresentationCapacityAvailable() const noexcept;
    void FinishPresentation(struct wp_presentation_feedback *, PresentationOutcome);
    void DispatchCompletedPresentations();
    void DeliverPresentation(PixelPresentation);
    void ConfirmPixelSubmission(PixelSubmissionId) noexcept;
    ShmBuffer *AcquireBuffer();
    void Emit(contracts::WindowEvent event);
    SubmitResult TrySubmit();
    SubmitResult CompleteSubmit(SubmitResult);
    int DispatchPending();
    bool FailConnection();
    bool WaitForOpenSync(bool &done, const WaylandOpenOptions &options);
    bool OpenRoundtrip(const WaylandOpenOptions &options);
    void ReapBuffers();
    static std::uint64_t InputTimeNs();
    contracts::InputSource PointerSource() const;
    contracts::InputSource KeyboardSource() const;
    contracts::InputSource TouchSource() const;
    contracts::KeyModifiers CurrentKeyModifiers() const;
    void ReleasePointer();
    void ReleaseKeyboard();
    void UpdateTouchCapability(wl_seat *, std::uint32_t);
    void ReleaseTouch();

    wp_presentation *presentation_{nullptr};

    struct PendingPresentation {
        struct wp_presentation_feedback *handle{};
        PixelSubmissionId submission{};
        bool committed{};
        std::optional<PresentationOutcome> completed;
    };

    std::array<PendingPresentation, 8> feedbacks_{};
    PixelSubmissionId last_pixel_submission_{};
    PixelSubmissionId frame_callback_submission_{};
    int presentation_count_{0};
    int discarded_count_{0};
    std::uint64_t wait_duration_ns_{};
    wl_display *display_{nullptr};
    wl_registry *registry_{nullptr};
    wl_compositor *compositor_{nullptr};
    wl_shm *shm_{nullptr};
    wl_seat *seat_{nullptr};
    std::uint32_t seat_global_name_{0};
    std::uint64_t seat_identity_{};
    std::uint64_t pointer_generation_{};
    std::uint64_t keyboard_generation_{};
    std::uint64_t touch_generation_{};
    wl_pointer *pointer_{nullptr};
    wl_keyboard *keyboard_{nullptr};
    wl_touch *touch_{nullptr};
    wl_surface *pointer_focus_surface_{};
    wl_surface *keyboard_focus_surface_{};

    struct PendingKeyboardFocus {
        wl_surface *surface{};
        bool focused{};
        contracts::InputSource source;
    };

    std::vector<PendingKeyboardFocus> pending_keyboard_focus_;
    std::vector<contracts::InputContactId> touch_contacts_;
    bool touch_frame_pending_{};
    xkb_context *keyboard_context_{};
    xkb_state *keyboard_state_{};
    xdg_wm_base *shell_{nullptr};
    zwlr_layer_shell_v1 *layer_shell_{nullptr};
    xdg_wm_dialog_v1 *dialog_manager_{};
    xdg_dialog_v1 *self_dialog_{};
    zxdg_exporter_v2 *foreign_exporter_{};
    zxdg_exported_v2 *exported_toplevel_{};
    zxdg_importer_v2 *foreign_importer_{};
    zxdg_imported_v2 *imported_parent_{};
    std::string exported_handle_;
    bool require_foreign_parent_{};
    wl_surface *surface_{nullptr};
    prism_surface_effect_manager_v1 *effect_manager_{};
    prism_surface_effect_v1 *surface_effect_{};
    prism_surface_anchor_manager_v1 *anchor_manager_{};
    prism_surface_anchor_v1 *surface_anchor_{};
    prism_window_decoration_manager_v1 *decoration_manager_{};
    bool backdrop_supported_{};
    bool contour_supported_{};
    bool popup_backdrop_supported_{};
    std::vector<contracts::SurfaceEffectRegion> sent_effects_;
    std::vector<contracts::ResolvedSurfaceAnchor> sent_anchors_;
    std::vector<contracts::SurfaceInputRegion> sent_input_;
    bool input_sent_{};
    xdg_surface *xdg_surface_{nullptr};
    xdg_toplevel *toplevel_{nullptr};
    zwlr_layer_surface_v1 *layer_surface_{nullptr};
    std::optional<contracts::LayerSurfaceConfig> applied_layer_config_;
    std::vector<WaylandPopup *> popups_;
    std::vector<WaylandDialog *> dialogs_;
    std::vector<WaylandDecoration *> decorations_;
    bool closing_{};
    bool destructing_{};
    wl_callback *frame_callback_{nullptr};
    std::vector<std::unique_ptr<ShmBuffer>> buffers_;
    std::function<void(const contracts::WindowEvent &)> event_handler_;
    std::function<void()> before_close_handler_;
    std::function<void(void *, int, int, int)> paint_handler_;
    std::function<SubmitResult(const SubmitRequest &)> prepare_submit_;
    std::function<bool()> commit_pixels_;
    std::function<void(SubmitResult)> on_submitted_;
    std::function<void(const PixelPresentation &)> presentation_handler_;
    SubmitStats submit_stats_{};
    contracts::WindowMetrics metrics_{};
    contracts::LogicalSize committed_logical_size_{};
    contracts::LogicalPoint pointer_position_{};
    int preferred_width_{640};
    int preferred_height_{400};
    int pending_width_{0};
    int pending_height_{0};
    int configure_count_{0};
    int frame_done_count_{0};
    int pointer_enter_count_{0};
    int pointer_button_count_{0};
    int key_count_{0};
    bool configured_{false};
    bool mapped_{false};
    bool update_requested_{false};
    bool force_pixels_{false};
    bool state_pending_{false};
    bool failed_{false};
    bool dispatching_{false};
    bool deferred_close_{false};
    bool submission_deferred_{false};
    bool close_requested_{false};
};

} // namespace prism::platform
