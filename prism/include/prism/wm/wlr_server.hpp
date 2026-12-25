#pragma once
#include "prism/wm/render_policy.hpp"

#include "prism/contracts/layout_template.hpp"
#include "prism/core/noncopyable.hpp"
#include "prism/core/types.hpp"
#include "prism/decoration/tiling_drag_manager.hpp"
#include "prism/tree/tree_constraints.hpp"
#include "prism/wm/compositor.hpp"
#include "prism/wm/layout_control.hpp"
#include "prism/wm/performance.hpp"
#include "prism/wm/surface_effects.hpp"
#include "prism/wm/theme.hpp"

#include "prism/launch/control_protocol.hpp"
#include "prism/launch/stream.hpp"
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <sys/types.h>
#include <vector>

#include <wayland-server-core.h>

// Forward declarations of wlroots and wayland C structures
struct wl_display;
struct wl_event_loop;
struct wlr_backend;
struct wlr_renderer;
struct wlr_allocator;
struct wlr_compositor;
struct wlr_subcompositor;
struct wlr_output_layout;
struct wlr_scene;
struct wlr_scene_output;
struct wlr_scene_tree;
struct wlr_scene_rect;
struct wlr_scene_buffer;
struct wlr_scene_node;
struct wlr_xdg_shell;
struct wlr_xdg_surface;
struct wlr_xdg_toplevel;
struct wlr_xdg_popup;
struct wlr_xdg_decoration_manager_v1;
struct wlr_xdg_toplevel_decoration_v1;
struct wlr_layer_shell_v1;
struct wlr_layer_surface_v1;
struct wlr_scene_layer_surface_v1;
struct wlr_xdg_foreign_registry;
struct wlr_xdg_foreign_v2;
struct wlr_box;
struct wlr_seat;
struct wlr_data_control_manager_v1;
struct wlr_cursor;
struct wlr_xcursor_manager;
struct wlr_output;
struct wlr_input_device;
struct wlr_keyboard;
struct wlr_touch;
struct wlr_touch_down_event;
struct wlr_touch_motion_event;
struct wlr_seat_client;
struct wlr_virtual_keyboard_manager_v1;
struct wlr_virtual_keyboard_v1;
struct wlr_virtual_pointer_manager_v1;
struct wlr_virtual_pointer_v1_new_pointer_event;
struct wlr_surface;

namespace prism::ipc {
class IpcServer;
}

struct wlr_session;

namespace prism::wm {

class WlrShortcuts;
class WindowDecorationManager;

struct OutputModeInfo {
    int width{0};
    int height{0};
    int refresh_mhz{0};
    float refresh_hz{0.0f};
    bool preferred{false};
    bool current{false};
};

struct OutputInfo {
    std::string name;
    std::string make;
    std::string model;
    int width{0};
    int height{0};
    int refresh_mhz{0};
    float refresh_hz{0.0f};
    float current_fps{0.0f};
    bool adaptive_sync{false};
    std::vector<OutputModeInfo> modes;
};

class WlrServer;
struct WlrXdgView;
struct WlrLayerSurface;
struct WlrXdgPopup;
struct WlrKeyboardBinding;
struct WlrTouchBinding;
struct WlrPointerBinding;
class XdgDialogManager;
class SurfaceEffects;
class SurfaceGeometry;
class SurfaceProjection;
class GroupSurfaceGeometry;
class OutputFrameReuse;
struct WlrSurfaceWatch;

struct FrameWorkCounters {
    std::uint64_t frame_events{}, idle_skips{}, scene_commit_calls{}, scene_commit_noops{};
    std::uint64_t output_commits{}, output_buffer_commits{}, frame_done_dispatches{};
    std::uint64_t needs_frame_events{}, damage_events{};
    std::uint64_t output_reuse_candidates{}, output_reuse_hits{}, output_reuse_failures{};
    std::uint64_t layout_requests{}, effects_requests{}, mode_requests{};
    std::uint64_t surface_commits{}, surface_buffer_commits{}, surface_callback_commits{},
        surface_nonvisual_commits{};
};

struct WlrOutput {
    WlrOutput(struct wlr_output *out, WlrServer *server);
    ~WlrOutput();

    struct wlr_output *wlr_output{nullptr};
    struct wlr_scene_output *scene_output{nullptr};
    std::unique_ptr<OutputFrameReuse> frame_reuse;
    bool cursor_frame_demand{};
    WlrServer *server{nullptr};
    struct wl_listener frame;
    struct wl_listener present;
    struct wl_listener committed, needs_frame, damage;
    std::uint64_t last_present_ns{}, presented_count{}, discarded_count{};
    TimingSamples present_intervals;
    std::uint64_t last_frame_ns{};
    std::uint64_t layout_id{};
    struct wl_listener request_state;
    struct wl_listener destroy;
};

struct WlrServerSignals {
    struct wl_listener output_layout_change;
    struct wl_listener new_output;
    struct wl_listener new_input;
    struct wl_listener new_virtual_keyboard;
    struct wl_listener new_virtual_pointer;
    struct wl_listener new_xdg_toplevel;
    struct wl_listener new_xdg_popup;
    struct wl_listener new_toplevel_decoration;
    struct wl_listener new_layer_surface;
    struct wl_listener new_surface;
    struct wl_listener cursor_motion;
    struct wl_listener cursor_motion_absolute;
    struct wl_listener cursor_button;
    struct wl_listener cursor_axis;
    struct wl_listener cursor_frame;
    WlrServer *server{nullptr};
};

/**
 * @brief Wayland & wlroots Compositor Server Engine (Sway architecture)
 *        100% Native GPU Hardware Compositing via wlr_scene.
 *        Manages display lifecycle, multi-output DRM/KMS scanout, input seats,
 *        hardware cursors, and sub-millisecond GPU scene presentation.
 */
class WlrServer : public core::NonCopyable, private LayoutControlApplier {
public:
    enum class HighlightSource : std::uint8_t { BlueprintHover, BlueprintDrag, AiTarget };

    explicit WlrServer(std::shared_ptr<Compositor> compositor, WlrServerConfig config = {});
    ~WlrServer();

    bool Initialize(const std::string &socket_name = "");
    void Start();
    void AttachControl(int fd, int parent_pid);

    bool ControlHealthy() const
    {
        return !control_failed_;
    }

    // Called on the Wayland event loop. Validation precedes all state changes.
    contracts::ThemeApplied InstallTheme(const contracts::ThemeSnapshot &theme);

    // Event-loop thread only. Values never retain mutable tree/window pointers.
    std::shared_ptr<const contracts::LayoutSnapshot> GetLayoutSnapshot();
    void InvalidateLayoutSnapshot() noexcept;

    const contracts::ThemeSnapshot *GetTheme() const
    {
        return theme_snapshot_.get();
    }

    void Stop();

    void RunEventLoopIteration(int timeout_ms = 0);

    struct wl_display *GetDisplay() const
    {
        return wl_display_;
    }

    struct wl_event_loop *GetEventLoop() const
    {
        return wl_event_loop_;
    }

    struct wlr_backend *GetBackend() const
    {
        return backend_;
    }

    struct wlr_renderer *GetRenderer() const
    {
        return renderer_;
    }

    struct wlr_output_layout *GetOutputLayout() const
    {
        return output_layout_;
    }

    struct wlr_scene *GetScene() const
    {
        return scene_;
    }

    struct wlr_cursor *GetCursor() const
    {
        return cursor_;
    }

    struct wlr_seat *GetSeat() const
    {
        return seat_;
    }

    const std::string &GetSocketName() const
    {
        return socket_name_;
    }

    bool IsRunning() const
    {
        return running_;
    }

    void HandleNewOutput(struct wlr_output *output);
    void HandleNewInput(struct wlr_input_device *device);
    void HandleNewVirtualKeyboard(struct wlr_virtual_keyboard_v1 *keyboard);
    void HandleNewVirtualPointer(struct wlr_virtual_pointer_v1_new_pointer_event *event);
    void HandleNewXdgToplevel(struct wlr_xdg_toplevel *toplevel);
    void HandleNewXdgPopup(struct wlr_xdg_popup *popup);
    void HandleNewLayerSurface(struct wlr_layer_surface_v1 *layer_surface);
    void HandleLayerMap(WlrLayerSurface *surface);
    void HandleLayerUnmap(WlrLayerSurface *surface);
    void HandleLayerCommit(WlrLayerSurface *surface);
    void HandleLayerDestroy(WlrLayerSurface *surface);
    void HandleLayerNewPopup(WlrLayerSurface *surface, struct wlr_xdg_popup *popup);
    void HandleXdgMap(WlrXdgView *view);
    void HandleXdgCommit(WlrXdgView *view);
    void HandleXdgUnmap(WlrXdgView *view);
    void HandleXdgDestroy(WlrXdgView *view);
    void HandleXdgMaximize(WlrXdgView *view);
    void HandleXdgMinimize(WlrXdgView *view);
    void MinimizeXdgView(WlrXdgView *view);
    bool RestoreMinimizedNode(std::uint64_t node_id, std::uint32_t target_slot_id = 0U);
    bool ApplyLayoutTemplateCommand(std::uint64_t node_id, std::string_view template_id,
                                    std::uint32_t slot_index);
    void SetLayoutPopover(std::uint64_t node_id, contracts::LogicalRect anchor, bool open);
    void DismissLayoutPopover();
    void SetWindowDockAnchor(std::uint64_t node_id, contracts::LogicalRect anchor);
    void CleanupViewWindowState(WlrXdgView *view);
    WlrXdgView *FindViewByNodeId(std::uint64_t node_id) const;
    void HandleWindowWorkspaceCommand(const contracts::WorkspaceCommand &cmd);
    void HandleNewToplevelDecoration(struct wlr_xdg_toplevel_decoration_v1 *decoration);
    WlrXdgView *FindChromeDragTarget(const WlrXdgView *source, double gx, double gy) const;
    void CommitChromeDrag(WlrXdgView *source, WlrXdgView *target, tree::BlueprintDropZone zone);
    void UpdateFullscreenEdgeReveal(double gx, double gy);
    void SyncAllWindowDecorations();
    wlr_scene_tree *ChromeOverlayParentTree() const noexcept;
    void HandleXdgParentChanged(WlrXdgView *view);
    void HandleKeyboardKey(WlrKeyboardBinding *binding, void *event);
    void HandleKeyboardModifiers(WlrKeyboardBinding *binding);
    void HandleKeyboardKeymap(WlrKeyboardBinding *binding);
    void HandleKeyboardDestroy(WlrKeyboardBinding *binding);
    void HandleTouchDown(WlrTouchBinding *, const wlr_touch_down_event &);
    void HandleTouchMotion(WlrTouchBinding *, const wlr_touch_motion_event &);
    void HandleTouchUp(WlrTouchBinding *, std::uint32_t time_msec, std::int32_t contact);
    void HandleTouchCancel(WlrTouchBinding *, std::int32_t contact);
    void HandleTouchFrame();
    void HandleTouchDestroy(WlrTouchBinding *);
    void CloseFocusedXdgView();
    void HandleCursorMotion(uint32_t time_msec, double dx, double dy,
                            struct wlr_input_device *device = nullptr);
    void HandleCursorMotionAbsolute(uint32_t time_msec, double x, double y,
                                    struct wlr_input_device *device = nullptr);
    void HandleCursorButton(uint32_t time_msec, uint32_t button, uint32_t state,
                            struct wlr_input_device *device = nullptr);
    void HandlePointerDestroy(WlrPointerBinding *);
    void HandleCursorAxis(uint32_t time_msec, int axis, double value, int32_t discrete, int source,
                          int relative_direction);
    void HandleOutputFrame(WlrOutput *output);
    void HandleOutputCommit(const void *event);

    void HandleOutputNeedsFrame(WlrOutput *output);

    void HandleOutputDamage(WlrOutput *output)
    {
        ++frame_work_.damage_events;
        output->cursor_frame_demand = false;
    }

    void HandleNewSurface(wlr_surface *surface);
    void HandleSurfaceCommit(wlr_surface *surface);
    void HandleSurfaceMapState(wlr_surface *surface);
    void HandleSurfaceDestroy(wlr_surface *surface);
    void RemoveOutput(WlrOutput *output);

    std::shared_ptr<Compositor> GetCompositor() const
    {
        return compositor_;
    }

    // Dynamic Display & Mode control (Sway architecture)
    bool SetOutputMode(const std::string &name, int width, int height, int refresh_mhz = 0);
    bool SetAdaptiveSync(const std::string &name, bool enabled);
    std::vector<OutputInfo> GetOutputsInfo() const;

    float GetCurrentFps() const
    {
        return current_fps_;
    }

    uint64_t GetFrameCount() const
    {
        return frame_count_;
    }

    ipc::IpcServer *GetIpcServer() const
    {
        return ipc_server_.get();
    }

private:
    static bool FilterGlobal(const struct wl_client *client, const struct wl_global *global,
                             void *data);
    void InitializeIpc();
    std::string IpcOutputs(const std::string &, const std::vector<std::string> &);
    std::string IpcMode(const std::string &, const std::vector<std::string> &);
    std::string IpcStatus(const std::string &, const std::vector<std::string> &);
    std::string IpcDebug(const std::string &, const std::vector<std::string> &);
    std::string IpcLayout(const std::string &, const std::vector<std::string> &);
    std::string IpcFocus(const std::string &, const std::vector<std::string> &);
    std::string IpcSwap(const std::string &, const std::vector<std::string> &);
    std::string IpcWorkspace(const std::string &, const std::vector<std::string> &);
    std::string IpcWorkspaceCreate(const std::string &, const std::vector<std::string> &);
    std::string IpcWorkspaceRemove(const std::string &, const std::vector<std::string> &);
    std::string IpcOverview(const std::string &, const std::vector<std::string> &);
    std::string IpcMoveWorkspace(const std::string &, const std::vector<std::string> &);
    std::string IpcTree(const std::string &, const std::vector<std::string> &);
    std::string IpcClose(const std::string &, const std::vector<std::string> &);
    std::string IpcTheme(const std::string &, const std::vector<std::string> &);
    std::string IpcFold(const std::string &, const std::vector<std::string> &);
    std::string IpcFullscreen(const std::string &, const std::vector<std::string> &);
    std::string IpcPreset(const std::string &, const std::vector<std::string> &);
    std::string IpcEqualize(const std::string &, const std::vector<std::string> &);
    std::string IpcMoveNode(const std::string &, const std::vector<std::string> &);
    std::string IpcSetBoundaryRatio(const std::string &, const std::vector<std::string> &);
    std::string IpcFlipAxis(const std::string &, const std::vector<std::string> &);
    std::string IpcHighlight(const std::string &, const std::vector<std::string> &);
    std::string IpcAction(const std::string &, const std::vector<std::string> &);
    std::string IpcBenchmark(const std::string &, const std::vector<std::string> &);

    void HandleEffectsWake();
    static void HandleEffectsIdle(void *data);
    void InitSceneGraph();
    void UpdateSceneGraph(int width, int height, float dt = 0.016f);
    void FocusXdgView(WlrXdgView *view);
    void ArrangeXdgViews();
    void SynchronizeXdgFocus();
    friend class XdgDialogManager;
    friend class WindowDecorationManager;
    WlrXdgView *FindXdgViewByToplevel(const wlr_xdg_toplevel *toplevel) const;
    bool ValidateDialogParent(const WlrXdgView *view, const WlrXdgView *parent) const;
    wlr_box DialogWorkArea(wlr_output *target) const;
    void ArrangeSingleDialog(WlrXdgView *view);
    void FocusStandaloneDialog(WlrXdgView *view);
    bool RefreshDialogRelation(WlrXdgView *view);
    void ArrangeXdgDialogs();
    void CloseXdgDialogs(WlrXdgView *parent);
    WlrXdgView *ActiveModalDialog(WlrXdgView *parent) const;
    WlrXdgView *DialogFocusTarget(WlrXdgView *view) const;
    bool DialogInputAllowed(WlrXdgView *view) const;
    WlrXdgView *ResolveTargetXdgView(std::string_view selector, std::string &error) const;
    void SetXdgFullscreen(WlrXdgView *view, bool enabled);
    friend struct WlrXdgPopup;
    WlrXdgView *XdgOwner(wlr_surface *surface) const;
    WlrLayerSurface *FindLayerSurface(wlr_surface *surface) const noexcept;
    WlrXdgPopup *FindXdgPopup(wlr_surface *surface) const;
    void ConfigureXdgPopup(WlrXdgPopup *popup);
    void DismissXdgPopup(WlrXdgPopup *popup);
    void RemoveXdgPopup(WlrXdgPopup *popup);
    void CloseXdgPopups(WlrXdgView *owner = nullptr);
    void CloseXdgPopupsForSurface(wlr_surface *owner_surface);
    void DismissOtherPopups(wlr_surface *clicked_owner_surface);
    void RestorePopupFocus();
    WlrXdgView *UpdateXdgPointerFocus(uint32_t time_msec);
    void AttachTouchDevice(wlr_touch *);
    void CancelTouchDevice(WlrTouchBinding *);
    void CancelTouchClient(wlr_seat_client *);
    void CancelTouchesForSurface(wlr_surface *);
    std::int32_t AllocateTouchId();
    enum class FrameReason { Layout, Effects, Mode };
    void ScheduleFrames(FrameReason reason);
    void InvalidateEffects();
    void InvalidateRimEffects();
    std::vector<SurfaceEffects::Target> PopupEffectTargets() const;
    std::vector<SurfaceEffects::Target> LayerEffectTargets() const;
    bool UpdateSurfaceEffects();
    void ReconcileDialogPresentations();
    void ReconcilePopupPresentations();
    void BeginPopupExitPresentation(WlrXdgPopup *);
    void DropPopupPresentation(WlrXdgPopup *);
    void ClearPopupPresentations(bool forget = false);
    void CloseDialogPresentation(WlrXdgView *, bool exiting = true);
    bool PrepareDialogPresentations();
    void SubmitDialogPresentations(bool success);
    bool DialogPresentationsNeedFrame() const noexcept;
    bool DialogPresentationInputAllowed(WlrXdgView *) const;
    void ClearDialogPresentations(bool forget = false);
    void ReturnWindowToNative(WlrXdgView *);

    WlrServerSignals signals_{};
    std::shared_ptr<Compositor> compositor_;
    const WlrServerConfig config_;
    std::string socket_name_;
    bool running_{false};

    struct wl_display *wl_display_{nullptr};
    struct wl_event_loop *wl_event_loop_{nullptr};
    struct wl_event_source *effects_idle_{nullptr};
    struct wlr_backend *backend_{nullptr};
    struct wlr_renderer *renderer_{nullptr};
    struct wlr_session *session_{nullptr};
    bool moving_cursor_{};
    struct wlr_allocator *allocator_{nullptr};
    struct wlr_allocator *offscreen_allocator_{nullptr};
    struct wlr_compositor *wlr_compositor_{nullptr};
    struct wlr_subcompositor *subcompositor_{nullptr};
    struct wlr_output_layout *output_layout_{nullptr};
    struct wlr_cursor *cursor_{nullptr};
    struct wlr_xcursor_manager *cursor_mgr_{nullptr};
    struct wlr_seat *seat_{nullptr};
    struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_manager_{nullptr};
    struct wlr_virtual_pointer_manager_v1 *virtual_pointer_manager_{nullptr};
    struct wlr_data_control_manager_v1 *data_control_manager_{nullptr};
    struct wlr_xdg_shell *xdg_shell_{nullptr};
    struct wlr_xdg_decoration_manager_v1 *xdg_decoration_manager_{nullptr};
    struct wlr_layer_shell_v1 *layer_shell_{nullptr};
    struct wlr_xdg_foreign_registry *foreign_registry_{nullptr};
    struct wlr_xdg_foreign_v2 *foreign_v2_{nullptr};

    // Hardware GPU wlr_scene graph trees
    struct wlr_scene *scene_{nullptr};
    struct wlr_scene_tree *background_tree_{nullptr};
    struct wlr_scene_tree *bottom_tree_{nullptr};
    struct wlr_scene_tree *windows_tree_{nullptr};
    struct wlr_scene_tree *chrome_tree_{nullptr};
    struct wlr_scene_tree *overlay_tree_{nullptr};
    struct wlr_scene_tree *hud_tree_{nullptr};

    // GPU-native geometry nodes
    struct wlr_scene_rect *wallpaper_rect_{nullptr};
    struct wlr_scene_rect *bg_sky_mid_{nullptr};
    struct wlr_scene_rect *bg_sunset_glow_{nullptr};
    struct wlr_scene_rect *bg_sunset_horizon_{nullptr};
    struct wlr_scene_rect *bg_silhouette_{nullptr};
    struct wlr_scene_rect *bg_water_glow_{nullptr};

    struct wlr_scene_rect *top_bar_rect_{nullptr};
    struct wlr_scene_rect *top_bar_border_{nullptr};
    struct wlr_scene_rect *top_bar_icon_{nullptr};
    struct wlr_scene_rect *top_bar_clock_pill_{nullptr};
    struct wlr_scene_rect *top_bar_clock_handle_{nullptr};
    struct wlr_scene_rect *top_bar_wifi_pill_{nullptr};
    struct wlr_scene_rect *top_bar_battery_pill_{nullptr};
    struct wlr_scene_rect *top_bar_bell_pill_{nullptr};

    struct wlr_scene_rect *split_divider_line_{nullptr};
    struct wlr_scene_rect *split_divider_pill_{nullptr};

    struct wlr_scene_rect *dock_border_rect_{nullptr};
    struct wlr_scene_rect *dock_bg_rect_{nullptr};
    struct wlr_scene_rect *dock_launcher_card_{nullptr};
    std::vector<struct wlr_scene_rect *> dock_launcher_tiles_;
    struct wlr_scene_rect *dock_separator_{nullptr};
    std::vector<struct wlr_scene_rect *> dock_icon_rects_;
    std::vector<struct wlr_scene_rect *> dock_active_dots_;
    struct wlr_scene_rect *dock_active_dot_{nullptr};

    struct wlr_scene_rect *hud_bg_rect_{nullptr};
    struct wlr_scene_rect *hud_border_rect_{nullptr};
    struct wlr_scene_rect *hud_status_pill_{nullptr};

    std::unique_ptr<decoration::TilingDragManager> drag_manager_;

    std::vector<std::unique_ptr<WlrOutput>> outputs_;
    std::vector<std::unique_ptr<WlrXdgView>> xdg_views_;
    std::vector<std::unique_ptr<WlrLayerSurface>> layer_surfaces_;
    std::vector<std::unique_ptr<WlrXdgPopup>> xdg_popups_;
    std::unique_ptr<XdgDialogManager> dialog_manager_;
    std::unique_ptr<SurfaceEffects> surface_effects_;
    std::map<WlrXdgView *, std::unique_ptr<SurfaceProjection>> window_projections_;
    std::map<WlrXdgView *, WlrXdgView *> presented_dialogs_;
    std::set<WlrXdgView *> native_presentation_pending_;
    std::map<WlrXdgPopup *, std::unique_ptr<SurfaceProjection>> popup_projections_;
    std::set<WlrXdgPopup *> presented_popups_;

    struct DialogExit {
        WlrXdgView *parent{};
        std::unique_ptr<SurfaceProjection> projection;
    };

    struct PopupExit {
        wlr_surface *owner_surface{};
        std::unique_ptr<SurfaceProjection> projection;
    };

    struct WorkspaceExit {
        std::unique_ptr<SurfaceProjection> projection;
    };

    std::vector<DialogExit> dialog_exits_;
    std::vector<PopupExit> popup_exits_;
    std::map<WlrXdgView *, std::unique_ptr<SurfaceProjection>> workspace_enters_;
    std::vector<WorkspaceExit> workspace_exits_;
    std::uint64_t projection_theme_generation_{};
    std::uint64_t workspace_theme_generation_{};
    std::uint64_t last_active_workspace_id_{};
    std::size_t last_active_workspace_index_{};
    std::map<wlr_surface *, std::unique_ptr<WlrSurfaceWatch>> surface_watches_;
    FrameWorkCounters frame_work_;

    struct Registration {
        launch::LaunchPermit permit;
        int pidfd{-1};
        bool consumed{};
        ~Registration();
    };

    void PumpControl();
    void PublishLayoutSnapshot();
    LayoutControlPrincipal LayoutPrincipal(const launch::LaunchPermit &) const;
    bool HasLayerSurfacePrivilege(const struct wl_client *client) const noexcept;
    void NotifyLayerSurface(WlrLayerSurface *surface, launch::ControlType type);
    core::Rect ArrangeLayerSurfaces(const core::Rect &output, bool fullscreen, bool immersive);
    WlrLayerSurface *RecoveryLayerSurface() const;
    WlrLayerSurface *ExclusiveKeyboardLayer() const noexcept;
    void HandleLayoutControl(const launch::ControlMessage &);
    void HandleWorkspaceCommand(const launch::ControlMessage &);
    void PublishLayoutControlNotifications();
    void RecordLayoutInput(wlr_surface *, contracts::LayoutInputProof);
    void CancelLayoutControlsForSurface(
        wlr_surface *,
        contracts::LayoutControlError error = contracts::LayoutControlError::InvalidInput);
    contracts::LayoutControlError ApplyLayoutIntent(const contracts::LayoutControlRequest &,
                                                    contracts::LayoutControlResult &) override;
    void SetWindowHighlight(HighlightSource source, std::uint64_t node_id, std::uint64_t ttl_ms = 0,
                            std::string_view activity_label = {});
    void ClearWindowHighlight(HighlightSource source);
    void ClearAllWindowHighlights();
    bool AdvanceWindowHighlights(std::uint64_t now_ns);
    void SubmitXdgSize(WlrXdgView *);
    tree::TreeLayoutConfig CurrentTreeLayout() const;
    void ReconcileGroupModes();
    bool GroupImmersive() const;
    bool GroupControlsHidden() const;
    bool SetGroupMode(std::uint64_t workspace, contracts::LayoutGroupMode);
    bool ClearGroupFullscreen(std::uint64_t workspace);
    void RestoreDesktopGroup(bool all = false);
    void ArrangeGroupTransition();
    struct wlr_scene_tree *LayerTreeFor(std::uint32_t layer) const noexcept;
    core::Rect WorkArea(int width, int height) const;
    bool ConsumeGroupPointer(std::uint32_t button, std::uint32_t state, wlr_input_device *device);
    void UpdateGroupRecovery();
    bool ConstrainRecoveryFocus(wlr_surface *surface, double x, double y) const;
    core::Rect PrimaryLogicalBounds() const;
    static void HandleOutputLayoutChange(wl_listener *, void *);
    void NotifyView(WlrXdgView *view, launch::ControlType type);
    std::unique_ptr<launch::Stream> control_;
    std::map<pid_t, std::unique_ptr<Registration>> registrations_;
    std::uint64_t control_session_{};
    bool control_failed_{};
    std::shared_ptr<const contracts::LayoutSnapshot> layout_snapshot_;
    std::shared_ptr<const tree::TreeSnapshot> layout_tree_snapshot_;
    std::uint64_t layout_theme_generation_{}, layout_sent_revision_{}, next_output_id_{1};
    std::uint64_t layout_constraints_generation_{}, layout_observed_constraints_generation_{};
    bool layout_snapshot_dirty_{true}, layout_subscribed_{};
    LayoutControlAuthority layout_controls_;

    struct HighlightSlot {
        std::uint64_t node_id{};
        std::uint64_t expires_ns{};
    };

    struct HighlightMotionParams {
        float attack_rate{8.5f};
        float decay_rate{5.5f};
        float phase_speed{2.4f};
        bool instant{false};
    };

    HighlightSlot &HighlightSlotFor(HighlightSource source) noexcept;
    HighlightMotionParams ResolveHighlightMotion() const noexcept;
    std::array<const Window *, 3> ResolveHighlightedWindows() const noexcept;
    bool StepViewHighlight(WlrXdgView &view, const std::array<const Window *, 3> &targets,
                           const HighlightMotionParams &params, float dt,
                           bool &any_active) const noexcept;

    static constexpr std::size_t kMaxSurfaceGeometries = 8;
    SurfaceGeometry *FindSurfaceGeometry(const WlrXdgView *view) const noexcept;
    SurfaceGeometry *FindSurfaceGeometryForSurface(wlr_surface *surface) const noexcept;
    SurfaceGeometry *FindSurfaceGeometryForNode(const wlr_scene_node *node) const noexcept;
    bool HasSurfaceGeometries() const noexcept;
    bool SurfaceGeometriesNeedFrame() const noexcept;
    void RestoreSurfaceGeometries() noexcept;
    void EraseSurfaceGeometry(const WlrXdgView *view) noexcept;
    void ClearSurfaceGeometries() noexcept;

    contracts::LogicalRect ComputeOverviewStageBounds() const;
    void SetOverview(bool active);
    void ToggleOverview();
    void RefreshOverviewGeometries(bool animate_from_native, int slide_direction = 0);
    bool PrepareOverviewGeometries();
    void FinishOverviewGeometries(bool submitted);
    bool OverviewNeedsFrame() const noexcept;
    void RestoreOverviewGeometries() noexcept;
    void RestoreOverviewGeometryForSurface(wlr_surface *surface) noexcept;
    void EraseOverviewGeometry(const WlrXdgView *view) noexcept;
    void ClearOverviewGeometries() noexcept;
    SurfaceGeometry *FindOverviewGeometry(const WlrXdgView *view) const noexcept;
    SurfaceGeometry *FindOverviewGeometryForSurface(wlr_surface *surface) const noexcept;
    SurfaceGeometry *FindOverviewGeometryForNode(const wlr_scene_node *node) const noexcept;
    bool HandleOverviewPointerButton(double lx, double ly, uint32_t button, uint32_t state);
    bool ExecuteWmShortcut(std::uint16_t wm_action, std::int32_t arg, bool &needs_arrange);
    bool HasActiveProjections() const noexcept;
    void UpdateDirectScanout() noexcept;
    double OutputScaleAt(double cx, double cy) const noexcept;
    int CaptureWorkspaceExitTransition();
    void StartWorkspaceEnterTransition(int direction);
    void DropWorkspaceViewTransition(WlrXdgView *view);
    void ClearWorkspaceTransitions();
    void RestoreWorkspaceTransitionNatives();
    void PrepareWorkspaceTransitions();
    void SubmitWorkspaceTransitions(bool success);
    bool WorkspaceTransitionsNeedFrame() const noexcept;

    std::array<HighlightSlot, 3> highlight_slots_{};
    std::uint64_t highlight_last_tick_ns_{0};
    float highlight_phase_{0.0f};
    std::uint64_t ai_activity_expires_ns_{0};
    std::string ai_activity_label_;
    std::unique_ptr<WlrShortcuts> shortcuts_;
    std::unique_ptr<WindowDecorationManager> window_decorations_;
    std::vector<std::unique_ptr<SurfaceGeometry>> surface_geometries_;
    std::vector<std::unique_ptr<SurfaceGeometry>> overview_geometries_;
    std::unique_ptr<GroupSurfaceGeometry> group_geometry_;
    bool arranging_group_transition_{};
    bool overview_active_{};
    bool overview_exiting_{};
    contracts::LogicalRect overview_stage_bounds_{};
    contracts::LayoutTemplateCatalog layout_templates_;
    contracts::LayoutPopoverTarget layout_popover_{};
    bool fullscreen_bar_visible_{};
    std::uint64_t fullscreen_node_id_{};
    std::map<std::uint64_t, contracts::LogicalRect> dock_anchors_;

    struct GroupState {
        std::uint64_t output{}, revision{1};
        contracts::LayoutGroupMode mode{contracts::LayoutGroupMode::Normal};
    };

    std::map<std::uint64_t, GroupState> group_modes_;
    std::uint64_t recovery_workspace_{}, recovery_output_{};
    core::Rect recovery_output_bounds_{};
    bool recovery_visible_{};
    // A system-owned Down keeps all subsequent chord buttons until their Up,
    // even when the workspace/output changes while the button is held.
    std::set<std::pair<wlr_input_device *, std::uint32_t>> recovery_buttons_;
    std::vector<std::unique_ptr<WlrPointerBinding>> pointers_;
    wlr_input_device *control_pointer_device_{};
    std::vector<std::unique_ptr<WlrKeyboardBinding>> keyboards_;
    std::vector<std::unique_ptr<WlrTouchBinding>> touches_;
    std::int32_t next_touch_id_{};
    WlrXdgView *focused_xdg_view_{nullptr};
    core::Rect work_area_{};
    ThemeGeometry theme_{};
    std::shared_ptr<const contracts::ThemeSnapshot> theme_snapshot_;
    uint64_t last_frame_time_ns_{0};
    float current_fps_{0.0f};
    uint64_t frame_count_{0};
    std::uint64_t commit_successes_{}, commit_failures_{}, pointer_events_{};
    TimingSamples frame_cpu_, effects_cpu_, commit_cpu_, pointer_event_age_;

    std::unique_ptr<ipc::IpcServer> ipc_server_;
};

} // namespace prism::wm
