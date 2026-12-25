#pragma once

#include "prism/contracts/theme.hpp"
#include "prism/contracts/types.hpp"
#include "prism/tree/tree_node.hpp"

#include <wayland-server-core.h>

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

struct wl_global;
struct wl_resource;
struct wlr_scene_rect;
struct wlr_scene_tree;
struct wlr_surface;

namespace prism::wm {

class WlrServer;
struct WlrXdgView;

// Pure compositor-side manager for external Lumen/Skia window decoration surfaces
// bound via prism_window_decoration_v1. Performs zero UI drawing, font loading,
// or icon decoding.
class WindowDecorationManager {
public:
    explicit WindowDecorationManager(WlrServer *server);
    ~WindowDecorationManager();

    WindowDecorationManager(const WindowDecorationManager &) = delete;
    WindowDecorationManager &operator=(const WindowDecorationManager &) = delete;

    bool Ready() const noexcept
    {
        return global_ != nullptr;
    }

    wl_global *Global() const noexcept
    {
        return global_;
    }

    static int HeaderHeightForTheme(const contracts::ThemeSnapshot *theme) noexcept;
    static int CornerSkirtForTheme(const contracts::ThemeSnapshot *theme) noexcept;

    void SyncView(WlrXdgView *view, const contracts::ThemeSnapshot *theme);
    void DetachView(WlrXdgView *view);

    WlrXdgView *OwnerViewForSurface(wlr_surface *surface) const noexcept;

    bool IsDragging() const noexcept;
    void UpdateDragMotion(double global_x, double global_y, const contracts::ThemeSnapshot *theme);
    bool HandlePointerRelease(std::uint32_t button);
    void CancelDrag();

private:
    struct Binding {
        WindowDecorationManager *manager{nullptr};
        wl_resource *resource{nullptr};
        wlr_surface *surface{nullptr};
        WlrXdgView *view{nullptr};
        std::uint64_t node_id{0U};
        wlr_scene_tree *scene_tree{nullptr};
        wl_listener surface_destroy{};
        int configured_width{0};
        int configured_header_height{0};
        int configured_corner_skirt{0};
        bool closed_sent{false};

        ~Binding();
    };

    struct DragState {
        bool active{false};
        WlrXdgView *source{nullptr};
        WlrXdgView *target{nullptr};
        tree::BlueprintDropZone zone{tree::BlueprintDropZone::Center};
        wlr_scene_tree *preview_tree{nullptr};
        wlr_scene_rect *preview_fill{nullptr};
        wlr_scene_rect *preview_top{nullptr};
        wlr_scene_rect *preview_bottom{nullptr};
        wlr_scene_rect *preview_left{nullptr};
        wlr_scene_rect *preview_right{nullptr};
    };

    static void BindGlobal(wl_client *client, void *data, std::uint32_t version, std::uint32_t id);
    static void ManagerDestroy(wl_client *client, wl_resource *resource);
    static void BindDecoration(wl_client *client, wl_resource *manager_resource, std::uint32_t id,
                               wl_resource *surface_resource, std::uint32_t node_id_hi,
                               std::uint32_t node_id_lo);
    static void DecorationDestroy(wl_client *client, wl_resource *resource);
    static void DecorationStartMove(wl_client *client, wl_resource *resource, std::uint32_t serial);
    static void ResourceDestroyed(wl_resource *resource);
    static void SurfaceDestroyed(wl_listener *listener, void *data);
    static void RoleCommit(wlr_surface *surface);
    static void RoleDestroy(wlr_surface *surface);

    void ConfigureBinding(Binding &binding, const contracts::ThemeSnapshot *theme);
    void DetachBindingScene(Binding &binding);
    void RemoveBinding(Binding *binding);
    void BeginMoveForView(WlrXdgView *view);
    void EnsureDragPreviewNodes();
    void HideDragPreview();
    void UpdateDragPreviewGeometry(const contracts::LogicalRect &rect,
                                   const contracts::ThemeSnapshot *theme);

    WlrServer *server_{nullptr};
    wl_global *global_{nullptr};
    std::vector<std::unique_ptr<Binding>> bindings_;
    std::map<wlr_surface *, Binding *> by_surface_;
    std::map<WlrXdgView *, Binding *> by_view_;
    DragState drag_;
};

} // namespace prism::wm
