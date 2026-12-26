#pragma once

#include "prism/contracts/surface_anchor.hpp"

#include <wayland-server-core.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

struct wl_global;
struct wl_resource;
struct wlr_surface;

namespace prism::wm {

class WlrServer;

struct ProjectedSurfaceAnchor {
    contracts::LogicalRect global_bounds{};
    double corner_radius{};
};

// Pure compositor-side manager for Wayland double-buffered surface-local anchors
// bound via prism_surface_anchors_v1. Projects local bounds into live scene space
// on demand using the owning wl_surface scene node transform.
class SurfaceAnchorManager {
public:
    explicit SurfaceAnchorManager(WlrServer *server);
    ~SurfaceAnchorManager();

    SurfaceAnchorManager(const SurfaceAnchorManager &) = delete;
    SurfaceAnchorManager &operator=(const SurfaceAnchorManager &) = delete;

    bool Ready() const noexcept
    {
        return global_ != nullptr;
    }

    wl_global *Global() const noexcept
    {
        return global_;
    }

    std::optional<ProjectedSurfaceAnchor>
    ResolveGlobalAnchor(contracts::SurfaceAnchorTargetKind kind,
                        std::uint64_t target_id) const noexcept;

private:
    struct SurfaceState {
        SurfaceAnchorManager *manager{nullptr};
        wl_resource *resource{nullptr};
        wlr_surface *surface{nullptr};
        wl_listener commit{};
        wl_listener destroy{};
        std::vector<contracts::ResolvedSurfaceAnchor> pending;
        std::vector<contracts::ResolvedSurfaceAnchor> committed;

        ~SurfaceState();
    };

    static void BindGlobal(wl_client *client, void *data, std::uint32_t version, std::uint32_t id);
    static void ManagerDestroy(wl_client *client, wl_resource *resource);
    static void GetSurfaceAnchors(wl_client *client, wl_resource *manager_resource,
                                  std::uint32_t id, wl_resource *surface_resource);
    static void AnchorDestroy(wl_client *client, wl_resource *resource);
    static void AnchorClear(wl_client *client, wl_resource *resource);
    static void AnchorSet(wl_client *client, wl_resource *resource, std::uint32_t target_kind,
                          std::uint32_t target_id_hi, std::uint32_t target_id_lo, wl_fixed_t x,
                          wl_fixed_t y, wl_fixed_t width, wl_fixed_t height,
                          wl_fixed_t corner_radius);
    static void ResourceDestroyed(wl_resource *resource);
    static void SurfaceCommitted(wl_listener *listener, void *data);
    static void SurfaceDestroyed(wl_listener *listener, void *data);

    void RemoveState(SurfaceState *state);

    WlrServer *server_{nullptr};
    wl_global *global_{nullptr};
    std::vector<std::unique_ptr<SurfaceState>> states_;
    std::map<wlr_surface *, SurfaceState *> by_surface_;
};

} // namespace prism::wm
