#include "wlr_surface_anchors.hpp"

#include "prism-surface-anchors-v1-server.h"
#include "wlr_server_internal.hpp"

#include <algorithm>
#include <new>

namespace prism::wm {

SurfaceAnchorManager::SurfaceState::~SurfaceState()
{
    wl_list_remove(&commit.link);
    wl_list_remove(&destroy.link);
}

SurfaceAnchorManager::SurfaceAnchorManager(WlrServer *server) : server_(server)
{
    if (server_ && server_->GetDisplay()) {
        global_ = wl_global_create(server_->GetDisplay(),
                                   &prism_surface_anchor_manager_v1_interface, 1, this, BindGlobal);
    }
}

SurfaceAnchorManager::~SurfaceAnchorManager()
{
    while (!states_.empty()) {
        auto *res = states_.back()->resource;
        if (res) {
            wl_resource_destroy(res);
        } else {
            RemoveState(states_.back().get());
        }
    }
    if (global_) {
        wl_global_destroy(global_);
        global_ = nullptr;
    }
}

void SurfaceAnchorManager::BindGlobal(wl_client *client, void *data, std::uint32_t version,
                                      std::uint32_t id)
{
    auto *self = static_cast<SurfaceAnchorManager *>(data);
    if (!self || !self->server_ || !self->server_->HasLayerSurfacePrivilege(client)) {
        wl_client_post_implementation_error(
            client, "Client lacks wm.layer_surface capability for prism_surface_anchors_v1");
        return;
    }

    auto *resource = wl_resource_create(client, &prism_surface_anchor_manager_v1_interface,
                                        static_cast<int>(std::min(version, 1U)), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }

    static const struct prism_surface_anchor_manager_v1_interface kManagerImpl = {
        .destroy = ManagerDestroy,
        .get_surface_anchors = GetSurfaceAnchors,
    };
    wl_resource_set_implementation(resource, &kManagerImpl, self, nullptr);
}

void SurfaceAnchorManager::ManagerDestroy(wl_client *, wl_resource *resource)
{
    wl_resource_destroy(resource);
}

void SurfaceAnchorManager::GetSurfaceAnchors(wl_client *client, wl_resource *manager_resource,
                                             std::uint32_t id, wl_resource *surface_resource)
{
    auto *self = static_cast<SurfaceAnchorManager *>(wl_resource_get_user_data(manager_resource));
    if (!self || !surface_resource) {
        wl_resource_post_error(manager_resource, PRISM_SURFACE_ANCHOR_V1_ERROR_INVALID_ANCHOR,
                               "Invalid surface anchor request");
        return;
    }

    auto *surface = wlr_surface_from_resource(surface_resource);
    if (!surface) {
        wl_resource_post_error(manager_resource, PRISM_SURFACE_ANCHOR_V1_ERROR_SURFACE_GONE,
                               "Target wl_surface no longer exists");
        return;
    }

    if (self->by_surface_.contains(surface)) {
        wl_resource_post_error(manager_resource, PRISM_SURFACE_ANCHOR_V1_ERROR_INVALID_ANCHOR,
                               "Surface already has an active prism_surface_anchor_v1 object");
        return;
    }

    auto state = std::make_unique<SurfaceState>();
    state->manager = self;
    state->surface = surface;
    wl_list_init(&state->commit.link);
    wl_list_init(&state->destroy.link);

    state->resource = wl_resource_create(client, &prism_surface_anchor_v1_interface, 1, id);
    if (!state->resource) {
        wl_client_post_no_memory(client);
        return;
    }

    static const struct prism_surface_anchor_v1_interface kAnchorImpl = {
        .destroy = AnchorDestroy,
        .clear = AnchorClear,
        .set_anchor = AnchorSet,
    };
    wl_resource_set_implementation(state->resource, &kAnchorImpl, state.get(), ResourceDestroyed);

    state->commit.notify = SurfaceCommitted;
    wl_signal_add(&surface->events.commit, &state->commit);
    state->destroy.notify = SurfaceDestroyed;
    wl_signal_add(&surface->events.destroy, &state->destroy);

    auto *raw = state.get();
    self->states_.push_back(std::move(state));
    self->by_surface_.emplace(surface, raw);
}

void SurfaceAnchorManager::AnchorDestroy(wl_client *, wl_resource *resource)
{
    wl_resource_destroy(resource);
}

void SurfaceAnchorManager::AnchorClear(wl_client *, wl_resource *resource)
{
    auto *state = static_cast<SurfaceState *>(wl_resource_get_user_data(resource));
    if (!state || !state->surface) {
        wl_resource_post_error(resource, PRISM_SURFACE_ANCHOR_V1_ERROR_SURFACE_GONE,
                               "Associated wl_surface no longer exists");
        return;
    }
    state->pending.clear();
}

void SurfaceAnchorManager::AnchorSet(wl_client *, wl_resource *resource, std::uint32_t target_kind,
                                     std::uint32_t target_id_hi, std::uint32_t target_id_lo,
                                     wl_fixed_t x, wl_fixed_t y, wl_fixed_t width,
                                     wl_fixed_t height, wl_fixed_t corner_radius)
{
    auto *state = static_cast<SurfaceState *>(wl_resource_get_user_data(resource));
    if (!state || !state->surface) {
        wl_resource_post_error(resource, PRISM_SURFACE_ANCHOR_V1_ERROR_SURFACE_GONE,
                               "Associated wl_surface no longer exists");
        return;
    }

    const std::uint64_t target_id = (static_cast<std::uint64_t>(target_id_hi) << 32U) |
                                    static_cast<std::uint64_t>(target_id_lo);
    contracts::ResolvedSurfaceAnchor anchor{
        static_cast<contracts::SurfaceAnchorTargetKind>(target_kind),
        target_id,
        {wl_fixed_to_double(x), wl_fixed_to_double(y), wl_fixed_to_double(width),
         wl_fixed_to_double(height)},
        wl_fixed_to_double(corner_radius),
    };
    if (!contracts::IsValidResolvedSurfaceAnchor(anchor)) {
        wl_resource_post_error(resource, PRISM_SURFACE_ANCHOR_V1_ERROR_INVALID_ANCHOR,
                               "Invalid surface anchor target or geometry");
        return;
    }

    for (auto &existing : state->pending) {
        if (existing.target_kind == anchor.target_kind && existing.target_id == anchor.target_id) {
            existing = anchor;
            return;
        }
    }

    if (state->pending.size() >= contracts::kMaxSurfaceAnchors) {
        wl_resource_post_error(resource, PRISM_SURFACE_ANCHOR_V1_ERROR_INVALID_ANCHOR,
                               "Surface anchor limit exceeded");
        return;
    }
    state->pending.push_back(anchor);
}

void SurfaceAnchorManager::ResourceDestroyed(wl_resource *resource)
{
    auto *state = static_cast<SurfaceState *>(wl_resource_get_user_data(resource));
    if (!state) {
        return;
    }
    state->resource = nullptr;
    if (state->manager) {
        state->manager->RemoveState(state);
    }
}

void SurfaceAnchorManager::SurfaceCommitted(wl_listener *listener, void *)
{
    auto *state = WlContainerOf<SurfaceState>(listener, offsetof(SurfaceState, commit));
    if (!state) {
        return;
    }
    state->committed = state->pending;
}

void SurfaceAnchorManager::SurfaceDestroyed(wl_listener *listener, void *)
{
    auto *state = WlContainerOf<SurfaceState>(listener, offsetof(SurfaceState, destroy));
    if (!state) {
        return;
    }

    if (state->manager && state->surface) {
        state->manager->by_surface_.erase(state->surface);
    }
    wl_list_remove(&state->commit.link);
    wl_list_init(&state->commit.link);
    wl_list_remove(&state->destroy.link);
    wl_list_init(&state->destroy.link);
    state->surface = nullptr;
    state->pending.clear();
    state->committed.clear();
}

void SurfaceAnchorManager::RemoveState(SurfaceState *state)
{
    if (!state) {
        return;
    }
    if (state->surface) {
        by_surface_.erase(state->surface);
        state->surface = nullptr;
    }
    for (auto it = states_.begin(); it != states_.end(); ++it) {
        if (it->get() == state) {
            states_.erase(it);
            return;
        }
    }
}

std::optional<ProjectedSurfaceAnchor>
SurfaceAnchorManager::ResolveGlobalAnchor(contracts::SurfaceAnchorTargetKind kind,
                                          std::uint64_t target_id) const noexcept
{
    if (!server_ || !server_->GetScene() || target_id == 0U ||
        !contracts::ValidSurfaceAnchorTargetKind(kind)) {
        return std::nullopt;
    }

    for (const auto &state : states_) {
        if (!state || !state->surface) {
            continue;
        }
        for (const auto &anchor : state->committed) {
            if (anchor.target_kind != kind || anchor.target_id != target_id) {
                continue;
            }

            double origin_x = 0.0;
            double origin_y = 0.0;
            if (!SurfaceGlobalOrigin(server_->GetScene(), state->surface, origin_x, origin_y)) {
                return std::nullopt;
            }

            return ProjectedSurfaceAnchor{
                {origin_x + anchor.bounds.x, origin_y + anchor.bounds.y, anchor.bounds.width,
                 anchor.bounds.height},
                anchor.corner_radius,
            };
        }
    }
    return std::nullopt;
}

} // namespace prism::wm
