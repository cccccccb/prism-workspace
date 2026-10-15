#pragma once

#include <cstdint>
#include <memory>
#include <vector>
#include <wayland-server-core.h>

struct wlr_xdg_toplevel;

namespace prism::wm {
class WlrServer;
struct WlrXdgView;

class XdgDialogManager {
public:
    explicit XdgDialogManager(WlrServer *server);
    ~XdgDialogManager();
    bool Ready() const;
    void Attach(WlrXdgView *view);

private:
    struct Dialog {
        XdgDialogManager *manager{};
        wl_resource *resource{};
        wlr_xdg_toplevel *toplevel{};
        wl_listener destroy{};
        bool modal{};
        ~Dialog();
    };

    static void Bind(wl_client *, void *, std::uint32_t version, std::uint32_t id);
    static void Destroy(wl_client *, wl_resource *);
    static void GetDialog(wl_client *, wl_resource *, std::uint32_t, wl_resource *);
    static void SetModal(wl_client *, wl_resource *);
    static void UnsetModal(wl_client *, wl_resource *);
    static void ResourceGone(wl_resource *);
    static void ToplevelGone(wl_listener *, void *);
    void Update(Dialog *, bool attached);

    WlrServer *server_{};
    wl_global *global_{};
    std::vector<std::unique_ptr<Dialog>> dialogs_;
};
} // namespace prism::wm
