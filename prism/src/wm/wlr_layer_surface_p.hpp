#pragma once

#include <cstdint>
#include <sys/types.h>
#include <wayland-server-core.h>

struct wlr_layer_surface_v1;
struct wlr_scene_layer_surface_v1;

namespace prism::wm {
class WlrServer;

struct WlrLayerSurface {
    WlrServer *server{};
    wlr_layer_surface_v1 *layer_surface{};
    wlr_scene_layer_surface_v1 *scene_layer{};
    wl_listener map{}, unmap{}, commit{}, destroy{}, new_popup{};
    std::uint32_t current_layer{};
    pid_t pid{};
    std::uint64_t instance{};
    std::uint32_t wm_capabilities{};
    int x{}, y{}, width{}, height{};
    int last_full_x{}, last_full_y{}, last_full_w{}, last_full_h{};
    int last_usable_x{}, last_usable_y{}, last_usable_w{}, last_usable_h{};
    bool mapped{}, visible{}, needs_configure{true};

    WlrLayerSurface();
    ~WlrLayerSurface();

    static void Map(wl_listener *, void *);
    static void Unmap(wl_listener *, void *);
    static void Commit(wl_listener *, void *);
    static void Destroy(wl_listener *, void *);
    static void NewPopup(wl_listener *, void *);
};

void handle_server_new_layer_surface(wl_listener *, void *);
} // namespace prism::wm
