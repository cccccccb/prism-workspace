#pragma once

#include "prism/contracts/theme.hpp"
#include "prism/wm/window.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <sys/types.h>
#include <wayland-server-core.h>

struct wlr_xdg_toplevel;
struct wlr_scene_tree;

namespace prism::wm {
class WlrServer;

enum class OverlayAnchor : std::uint8_t {
    Center = 0,
    WorkAreaTopRight = 1,
    ParentBottomCenter = 2,
};

struct NativePresentation {
    contracts::LogicalRect bounds, source;
    contracts::ThemeDecoration decoration;
};

// One lifecycle record for a real Wayland toplevel. Geometry is a configure
// target; the last committed size is tracked independently by the Window.
struct WlrXdgView {
    WlrServer *server{};
    wlr_xdg_toplevel *toplevel{};
    wlr_scene_tree *scene_tree{};
    wl_listener map{}, commit{}, unmap{}, destroy{}, request_maximize{}, request_fullscreen{};
    wl_listener set_title{}, set_app_id{}, set_parent{};
    std::shared_ptr<Window> managed;
    int x{}, y{}, width{640}, height{400};
    bool mapped{}, visible{}, fullscreen{}, maximized{};
    WlrXdgView *dialog_parent{};
    bool dialog_hint{}, modal_hint{}, dialog{}, modal{}, dialog_orphaned{}, had_dialog_parent{};
    OverlayAnchor overlay_anchor{OverlayAnchor::Center};
    bool no_focus{false};
    std::optional<NativePresentation> presentation;
    std::uint32_t size_configure{};
    int configured_width{}, configured_height{};
    std::uint32_t tiled_edges{~std::uint32_t{0}};
    std::uint64_t instance{}, authorized_instance{};
    pid_t pid{};
    contracts::ShellSurfaceSpec shell_spec{};
    float prism_rim_intensity{0.0f};
    float prism_rim_phase{0.0f};

    bool IsShell() const noexcept
    {
        return shell_spec.IsShell();
    }

    WlrXdgView();
    ~WlrXdgView();
};
} // namespace prism::wm
