#pragma once

#include "prism/contracts/events.hpp"
#include "prism/contracts/surface_effect.hpp"
#include "prism/platform/child_surface.hpp"
#include "prism/platform/surface_effect_capabilities.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

struct wl_array;
struct wl_buffer;
struct wl_surface;
struct xdg_toplevel;
struct xdg_dialog_v1;
struct xdg_surface;
struct wp_presentation_feedback;
struct wl_callback;
struct wl_output;
struct prism_surface_effect_v1;

namespace prism::platform {
class WaylandWindow;
enum class SubmitResult;

using WaylandDialogTarget = WaylandSurfaceTarget;
using WaylandDialogInput = WaylandSurfaceInput;
using WaylandDialogPresentation = WaylandSurfacePresentation;
using WaylandDialogFrameReady = WaylandSurfaceFrameReady;
using WaylandDialogCloseReason = WaylandSurfaceCloseReason;
using WaylandDialogConfigure = WaylandSurfaceConfigure;
using WaylandDialogBufferLayout = WaylandSurfaceBufferLayout;
using WaylandDialogClosed = WaylandSurfaceClosed;
using WaylandDialogEvent = WaylandSurfaceEvent;

// An independent dialog toplevel on its parent's connection. All operations
// run on the parent owner thread; WaylandWindow::Pump dispatches every surface.
// The parent releases child GPU leases before destroying native proxies.
class WaylandDialog {
public:
    WaylandDialog() = default;
    ~WaylandDialog();
    WaylandDialog(const WaylandDialog &) = delete;
    WaylandDialog &operator=(const WaylandDialog &) = delete;
    WaylandDialog(WaylandDialog &&) = delete;
    WaylandDialog &operator=(WaylandDialog &&) = delete;

    // Requires a mapped parent and the standard xdg-dialog-v1 global. Only one
    // dialog may be active on a parent; opening never creates another connection.
    bool Open(WaylandWindow &, const std::string &app_id, const std::string &title,
              int preferred_width, int preferred_height, bool modal = true);
    void Close() noexcept;
    void SetEventHandler(std::function<void(const WaylandDialogEvent &)> handler);
    void SetInputHandler(std::function<void(const WaylandDialogInput &)> handler);
    void SetPresentationHandler(std::function<void(const WaylandDialogPresentation &)> handler);
    WaylandDialogTarget Target() const noexcept;
    PixelSubmissionId LastPixelSubmission() const noexcept;
    bool FrameCallbackPending() const noexcept;
    bool SurfaceStatePending() const noexcept;
    bool PresentationPending(PixelSubmissionId submission) const noexcept;
    // All state must belong to the expected native lifetime/configure. Pixels
    // are committed only after requesting this child's frame and feedback.
    // AwaitFrame does not invoke commit_pixels. Failure retires the child.
    // The commit callback must not Open, Close, Pump or destroy an owner.
    SubmitResult SubmitPixels(const WaylandDialogTarget &expected,
                              const std::function<bool()> &commit_pixels);
    // Metadata updates require an already committed compatible pixel layout.
    // No frame/feedback is created; input retains the last real pixel ID.
    // None is checked metadata adoption; incompatible/unmapped returns AwaitFrame.
    SubmitResult SubmitState(const WaylandDialogTarget &expected);
    // Stages only. The final pixel commit adopts this mask; shadows remain
    // excluded by the supplied functional regions.
    bool SetInputRegions(const WaylandDialogTarget &expected,
                         std::span<const contracts::SurfaceInputRegion> regions);
    WaylandSurfaceEffectCapabilities SurfaceEffectCapabilities() const noexcept;
    // Surface-local effects are staged for this lifetime/configure. Invalid or
    // unsupported lists fail atomically; a contour never becomes a rectangle.
    // Pixels/State adopt the complete list, while checked None retains it.
    bool SetSurfaceEffects(const WaylandDialogTarget &expected,
                           std::span<const contracts::SurfaceEffectRegion> regions);
    // A single backend release, before destroying this lifetime's proxies.
    // Keep its owner alive; it must not throw or call any Wayland owner Close,
    // Open, Pump or destructor. Only release GPU/WSI resources here. Closed
    // observers run after this hook.
    void SetBeforeCloseHandler(std::function<void()> handler);
    bool IsConfigured() const noexcept;
    bool IsClosed() const noexcept;
    const std::optional<WaylandDialogConfigure> &Configure() const noexcept;
    const std::optional<WaylandDialogBufferLayout> &BufferLayout() const noexcept;
    // Window geometry has protocol integer coordinates, equals the configured
    // size and lies inside a buffer of at most 4096 pixels on each axis.
    // Set/Reset only stage window geometry; neither operation commits pixels.
    // A new configure replaces the prior layout with geometry origin (0, 0).
    bool SetBufferLayout(const WaylandDialogBufferLayout &);
    bool ResetBufferLayout(std::uint64_t configure_generation);
    // Borrowed only after configure. It becomes null on dismissal/parent close.
    // EGL callers must SetBufferLayout for the current configure, size their
    // WSI to its buffer_size, then MakeCurrent before drawing/swapping. Raw EGL
    // posting is not automatically gated by these layout methods.
    wl_surface *Surface() const noexcept;
    // The caller owns the buffer. Size must match the current buffer layout;
    // no attach/commit is allowed before configure or after the lifetime ends.
    // With no explicit Set, this applies the default geometry at origin.
    bool AttachBuffer(wl_buffer *, int width, int height);

private:
    friend class WaylandWindow;
    static void FrameDone(void *, struct wl_callback *, std::uint32_t);
    static void PresentationOutput(void *, struct wp_presentation_feedback *, struct wl_output *);
    static void PresentationDone(void *, struct wp_presentation_feedback *, std::uint32_t,
                                 std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                                 std::uint32_t, std::uint32_t);
    static void PresentationDiscarded(void *, struct wp_presentation_feedback *);
    bool Matches(const WaylandDialogTarget &) const noexcept;
    bool PresentationCapacityAvailable() const noexcept;
    bool TrackPresentation(PixelSubmissionId);
    void FinishPresentation(struct wp_presentation_feedback *, PresentationOutcome);

    struct RetiredSubmission {
        std::array<std::optional<WaylandDialogInput>, 2> inputs;
        std::array<std::optional<WaylandDialogPresentation>, 8> presentations;
    };

    RetiredSubmission RetireSubmission() noexcept;
    void DeliverRetiredSubmission(const RetiredSubmission &) noexcept;
    void RevokeSubmission() noexcept;
    std::array<std::optional<WaylandDialogInput>, 2> TakeInputCancellation() noexcept;
    void CancelInput() noexcept;
    void RouteInput(contracts::WindowEvent) noexcept;
    void EmitInput(const WaylandDialogInput &) noexcept;
    void EmitPresentation(const WaylandDialogPresentation &) noexcept;
    bool CommitAttachedBuffer();
    void ResetSurfaceEffects() noexcept;
    void CloseSurfaceEffects() noexcept;
    static void SurfaceConfigure(void *, xdg_surface *, std::uint32_t);
    static void ToplevelConfigure(void *, xdg_toplevel *, std::int32_t, std::int32_t, wl_array *);
    static void ToplevelClose(void *, xdg_toplevel *);
    static void ToplevelConfigureBounds(void *, xdg_toplevel *, std::int32_t, std::int32_t);
    static void ToplevelCapabilities(void *, xdg_toplevel *, wl_array *);
    void Close(WaylandDialogCloseReason, bool notify = true) noexcept;
    void Emit(const WaylandDialogEvent &) noexcept;

    WaylandWindow *parent_{};
    wl_surface *surface_{};
    xdg_surface *xdg_surface_{};
    xdg_toplevel *toplevel_{};
    xdg_dialog_v1 *dialog_{};
    int preferred_width_{640};
    int preferred_height_{400};
    std::optional<contracts::LogicalRect> pending_bounds_;
    std::optional<WaylandDialogConfigure> configure_;
    std::optional<WaylandDialogBufferLayout> buffer_layout_;
    std::optional<WaylandDialogBufferLayout> committed_buffer_layout_;
    std::function<void(const WaylandDialogEvent &)> event_handler_;
    std::function<void()> before_close_handler_;
    std::function<void(const WaylandDialogInput &)> input_handler_;
    std::function<void(const WaylandDialogPresentation &)> presentation_handler_;

    struct PendingPresentation {
        struct wp_presentation_feedback *handle{};
        WaylandDialogTarget target;
        PixelSubmissionId submission;
        bool committed{};
    };

    std::array<PendingPresentation, 8> feedbacks_{};
    struct wl_callback *frame_callback_{};
    WaylandDialogTarget frame_target_, committed_target_;
    PixelSubmissionId last_pixel_submission_, frame_submission_;
    std::vector<contracts::SurfaceInputRegion> sent_input_;
    struct prism_surface_effect_v1 *surface_effect_{};
    std::vector<contracts::SurfaceEffectRegion> sent_effects_;
    wl_buffer *attached_buffer_{};
    int attached_width_{}, attached_height_{};
    std::uint64_t surface_lifetime_id_{};
    bool input_sent_{};
    bool submitting_{};
    bool state_pending_{};
    std::shared_ptr<bool> callback_alive_{std::make_shared<bool>(true)};
    std::uint64_t configure_generation_{};
    std::uint64_t lifetime_generation_{};
    bool closed_{true};
    bool closing_{};
    bool buffer_layout_applied_{};
};
} // namespace prism::platform
