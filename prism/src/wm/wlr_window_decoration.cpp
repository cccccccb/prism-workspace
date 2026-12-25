#include "wlr_window_decoration.hpp"

#include "prism-window-decoration-v1-server.h"
#include "wlr_server_internal.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace prism::wm {
namespace {

double ReadThemeNumber(const contracts::ThemeSnapshot *theme, std::string_view key, double fallback)
{
    if (!theme) {
        return fallback;
    }
    const auto val = contracts::ThemeNumberValue(*theme, key);
    return val ? *val : fallback;
}

contracts::Color ReadThemeColor(const contracts::ThemeSnapshot *theme, std::string_view key,
                                contracts::Color fallback)
{
    if (!theme) {
        return fallback;
    }
    const auto val = contracts::ThemeColorValue(*theme, key);
    return val ? *val : fallback;
}

std::array<float, 4> ColorToFloat4(contracts::Color c) noexcept
{
    const float a = c.a / 255.0f;
    return {(c.r / 255.0f) * a, (c.g / 255.0f) * a, (c.b / 255.0f) * a, a};
}

tree::BlueprintDropZone ComputeDropZone(const WlrXdgView &target, double gx, double gy) noexcept
{
    const double rel_x = (gx - target.x) / std::max(1, target.width);
    const double rel_y = (gy - target.y) / std::max(1, target.height);
    constexpr double kEdge = 0.26;
    if (rel_x < kEdge) {
        return tree::BlueprintDropZone::Left;
    }
    if (rel_x > 1.0 - kEdge) {
        return tree::BlueprintDropZone::Right;
    }
    if (rel_y < kEdge) {
        return tree::BlueprintDropZone::Up;
    }
    if (rel_y > 1.0 - kEdge) {
        return tree::BlueprintDropZone::Down;
    }
    return tree::BlueprintDropZone::Center;
}

contracts::LogicalRect DropPreviewRect(const WlrXdgView &target,
                                       tree::BlueprintDropZone zone) noexcept
{
    const double x = target.x;
    const double y = target.y;
    const double w = target.width;
    const double h = target.height;
    switch (zone) {
    case tree::BlueprintDropZone::Left:
        return {x, y, w * 0.5, h};
    case tree::BlueprintDropZone::Right:
        return {x + w * 0.5, y, w * 0.5, h};
    case tree::BlueprintDropZone::Up:
        return {x, y, w, h * 0.5};
    case tree::BlueprintDropZone::Down:
        return {x, y + h * 0.5, w, h * 0.5};
    case tree::BlueprintDropZone::Center:
        return {x, y, w, h};
    }
    return {x, y, w, h};
}

} // namespace

WindowDecorationManager::Binding::~Binding()
{
    wl_list_remove(&surface_destroy.link);
}

WindowDecorationManager::WindowDecorationManager(WlrServer *server) : server_(server)
{
    if (server_ && server_->GetDisplay()) {
        global_ =
            wl_global_create(server_->GetDisplay(), &prism_window_decoration_manager_v1_interface,
                             1, this, BindGlobal);
    }
}

WindowDecorationManager::~WindowDecorationManager()
{
    CancelDrag();
    if (drag_.preview_tree) {
        wlr_scene_node_destroy(&drag_.preview_tree->node);
        drag_.preview_tree = nullptr;
    }
    while (!bindings_.empty()) {
        auto *res = bindings_.back()->resource;
        if (res) {
            wl_resource_destroy(res);
        } else {
            RemoveBinding(bindings_.back().get());
        }
    }
    if (global_) {
        wl_global_destroy(global_);
        global_ = nullptr;
    }
}

int WindowDecorationManager::HeaderHeightForTheme(const contracts::ThemeSnapshot *theme) noexcept
{
    return static_cast<int>(
        std::lround(std::clamp(ReadThemeNumber(theme, "window_header_height", 28.0), 20.0, 44.0)));
}

int WindowDecorationManager::CornerSkirtForTheme(const contracts::ThemeSnapshot *theme) noexcept
{
    return static_cast<int>(
        std::lround(std::clamp(ReadThemeNumber(theme, "window_radius", 12.0), 0.0, 24.0)));
}

void WindowDecorationManager::RoleCommit(wlr_surface *surface)
{
    if (!surface) {
        return;
    }
    if (wlr_surface_has_buffer(surface)) {
        if (!surface->mapped) {
            wlr_surface_map(surface);
        }
    } else if (surface->mapped) {
        wlr_surface_unmap(surface);
    }
}

void WindowDecorationManager::RoleDestroy(wlr_surface *surface)
{
    if (surface && surface->mapped) {
        wlr_surface_unmap(surface);
    }
}

void WindowDecorationManager::BindGlobal(wl_client *client, void *data, std::uint32_t version,
                                         std::uint32_t id)
{
    auto *manager = static_cast<WindowDecorationManager *>(data);
    if (!manager || !manager->server_ || !manager->server_->HasLayerSurfacePrivilege(client)) {
        wl_client_post_implementation_error(client, "Client lacks window decoration privilege");
        return;
    }

    static const struct prism_window_decoration_manager_v1_interface kManagerImpl = {
        .destroy = ManagerDestroy,
        .bind_decoration = BindDecoration,
    };
    auto *resource = wl_resource_create(client, &prism_window_decoration_manager_v1_interface,
                                        std::min(version, 1U), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &kManagerImpl, manager, nullptr);
}

void WindowDecorationManager::ManagerDestroy(wl_client *, wl_resource *resource)
{
    wl_resource_destroy(resource);
}

void WindowDecorationManager::BindDecoration(wl_client *client, wl_resource *manager_resource,
                                             std::uint32_t id, wl_resource *surface_resource,
                                             std::uint32_t node_id_hi, std::uint32_t node_id_lo)
{
    auto *manager =
        static_cast<WindowDecorationManager *>(wl_resource_get_user_data(manager_resource));
    if (!manager || !manager->server_) {
        return;
    }
    if (!manager->server_->HasLayerSurfacePrivilege(client)) {
        wl_resource_post_error(manager_resource,
                               PRISM_WINDOW_DECORATION_MANAGER_V1_ERROR_UNAUTHORIZED,
                               "Client lacks window decoration privilege");
        return;
    }

    auto *surface = wlr_surface_from_resource(surface_resource);
    if (!surface || manager->by_surface_.contains(surface)) {
        wl_resource_post_error(manager_resource,
                               PRISM_WINDOW_DECORATION_MANAGER_V1_ERROR_ALREADY_BOUND,
                               "Decoration surface is invalid or already bound");
        return;
    }

    static const wlr_surface_role kWindowDecorationRole = {
        .name = "prism_window_decoration_v1",
        .no_object = false,
        .client_commit = nullptr,
        .commit = RoleCommit,
        .unmap = nullptr,
        .destroy = RoleDestroy,
    };
    if (!wlr_surface_set_role(surface, &kWindowDecorationRole, manager_resource,
                              PRISM_WINDOW_DECORATION_MANAGER_V1_ERROR_INVALID_SURFACE)) {
        return;
    }

    const std::uint64_t node_id =
        (static_cast<std::uint64_t>(node_id_hi) << 32) | static_cast<std::uint64_t>(node_id_lo);
    WlrXdgView *view = manager->server_->FindViewByNodeId(node_id);
    if (view && manager->by_view_.contains(view)) {
        wl_resource_post_error(manager_resource,
                               PRISM_WINDOW_DECORATION_MANAGER_V1_ERROR_ALREADY_BOUND,
                               "Target window already has an attached decoration");
        return;
    }

    try {
        auto binding = std::make_unique<Binding>();
        wl_list_init(&binding->surface_destroy.link);
        binding->manager = manager;
        binding->surface = surface;
        binding->node_id = node_id;
        binding->view = (view && !view->dialog && view->scene_tree) ? view : nullptr;
        auto *record = binding.get();

        record->resource = wl_resource_create(client, &prism_window_decoration_v1_interface, 1, id);
        if (!record->resource) {
            wl_client_post_no_memory(client);
            return;
        }

        static const struct prism_window_decoration_v1_interface kDecoImpl = {
            .destroy = DecorationDestroy,
            .start_move = DecorationStartMove,
        };
        wl_resource_set_implementation(record->resource, &kDecoImpl, record, ResourceDestroyed);
        wlr_surface_set_role_object(surface, record->resource);

        record->surface_destroy.notify = SurfaceDestroyed;
        wl_signal_add(&surface->events.destroy, &record->surface_destroy);

        manager->by_surface_[surface] = record;
        if (record->view) {
            manager->by_view_[record->view] = record;
            record->scene_tree =
                wlr_scene_subsurface_tree_create(record->view->scene_tree, surface);
            if (record->scene_tree) {
                wlr_scene_node_set_position(&record->scene_tree->node, 0, 0);
                if (record->view->xdg_tree) {
                    wlr_scene_node_place_below(&record->scene_tree->node,
                                               &record->view->xdg_tree->node);
                }
            }
        }
        manager->bindings_.push_back(std::move(binding));

        if (!record->view) {
            record->closed_sent = true;
            prism_window_decoration_v1_send_closed(record->resource);
            return;
        }
        manager->ConfigureBinding(*record, manager->server_->theme_snapshot_.get());
    } catch (const std::bad_alloc &) {
        wl_client_post_no_memory(client);
    }
}

void WindowDecorationManager::DecorationDestroy(wl_client *, wl_resource *resource)
{
    wl_resource_destroy(resource);
}

void WindowDecorationManager::DecorationStartMove(wl_client *, wl_resource *resource, std::uint32_t)
{
    auto *binding = static_cast<Binding *>(wl_resource_get_user_data(resource));
    if (!binding || !binding->manager || !binding->view || !binding->surface) {
        return;
    }
    auto *seat = binding->manager->server_ ? binding->manager->server_->seat_ : nullptr;
    if (!seat || !seat->pointer_state.focused_surface ||
        wlr_surface_get_root_surface(seat->pointer_state.focused_surface) != binding->surface) {
        return;
    }
    binding->manager->BeginMoveForView(binding->view);
}

void WindowDecorationManager::ResourceDestroyed(wl_resource *resource)
{
    auto *binding = static_cast<Binding *>(wl_resource_get_user_data(resource));
    if (!binding || !binding->manager) {
        return;
    }
    binding->resource = nullptr;
    binding->manager->RemoveBinding(binding);
}

void WindowDecorationManager::SurfaceDestroyed(wl_listener *listener, void *)
{
    auto *binding = WlContainerOf<Binding>(listener, offsetof(Binding, surface_destroy));
    if (!binding || !binding->manager) {
        return;
    }
    binding->manager->DetachBindingScene(*binding);
    binding->manager->by_surface_.erase(binding->surface);
    binding->surface = nullptr;
    wl_list_remove(&binding->surface_destroy.link);
    wl_list_init(&binding->surface_destroy.link);
}

void WindowDecorationManager::DetachBindingScene(Binding &binding)
{
    if (binding.scene_tree) {
        wlr_scene_node_destroy(&binding.scene_tree->node);
        binding.scene_tree = nullptr;
    }
}

void WindowDecorationManager::RemoveBinding(Binding *binding)
{
    if (!binding) {
        return;
    }
    if (drag_.source == binding->view || drag_.target == binding->view) {
        CancelDrag();
    }
    DetachBindingScene(*binding);
    if (binding->surface) {
        by_surface_.erase(binding->surface);
    }
    if (binding->view) {
        if (auto it = by_view_.find(binding->view); it != by_view_.end() && it->second == binding) {
            by_view_.erase(it);
        }
    }
    std::erase_if(bindings_,
                  [binding](const auto &item) { return !item || item.get() == binding; });
}

void WindowDecorationManager::ConfigureBinding(Binding &binding,
                                               const contracts::ThemeSnapshot *theme)
{
    if (!binding.view || !binding.resource) {
        return;
    }

    const bool show = binding.view->mapped && binding.view->visible && !binding.view->dialog &&
                      !binding.view->fullscreen && binding.view->header_height > 0 &&
                      binding.view->width > 0;
    if (binding.scene_tree) {
        wlr_scene_node_set_enabled(&binding.scene_tree->node, show);
        if (show && binding.view->xdg_tree) {
            wlr_scene_node_place_below(&binding.scene_tree->node, &binding.view->xdg_tree->node);
        }
    }
    if (!show) {
        return;
    }

    const int width = binding.view->width;
    const int header_h = binding.view->header_height;
    const int skirt =
        std::max(0, std::min(CornerSkirtForTheme(theme), binding.view->height - header_h));
    if (width != binding.configured_width || header_h != binding.configured_header_height ||
        skirt != binding.configured_corner_skirt) {
        binding.configured_width = width;
        binding.configured_header_height = header_h;
        binding.configured_corner_skirt = skirt;
        prism_window_decoration_v1_send_configure(binding.resource, width, header_h, skirt);
    }
}

void WindowDecorationManager::SyncView(WlrXdgView *view, const contracts::ThemeSnapshot *theme)
{
    const auto it = by_view_.find(view);
    if (it == by_view_.end() || !it->second) {
        return;
    }
    ConfigureBinding(*it->second, theme);
}

void WindowDecorationManager::DetachView(WlrXdgView *view)
{
    if (!view) {
        return;
    }
    if (drag_.source == view || drag_.target == view) {
        CancelDrag();
    }
    const auto it = by_view_.find(view);
    if (it == by_view_.end() || !it->second) {
        return;
    }
    Binding *binding = it->second;
    by_view_.erase(it);
    DetachBindingScene(*binding);
    binding->view = nullptr;
    if (binding->resource && !binding->closed_sent) {
        binding->closed_sent = true;
        prism_window_decoration_v1_send_closed(binding->resource);
    }
}

WlrXdgView *WindowDecorationManager::OwnerViewForSurface(wlr_surface *surface) const noexcept
{
    if (!surface) {
        return nullptr;
    }
    auto *root = wlr_surface_get_root_surface(surface);
    const auto it = by_surface_.find(root);
    return (it != by_surface_.end() && it->second) ? it->second->view : nullptr;
}

void WindowDecorationManager::BeginMoveForView(WlrXdgView *view)
{
    if (!view || !server_ || !server_->seat_ || server_->seat_->pointer_state.button_count == 0U ||
        view->dialog || view->fullscreen || !view->visible) {
        return;
    }

    server_->DismissLayoutPopover();
    server_->FocusXdgView(view);
    wlr_seat_pointer_notify_clear_focus(server_->seat_);
    drag_.active = true;
    drag_.source = view;
    drag_.target = nullptr;
    drag_.zone = tree::BlueprintDropZone::Center;
}

bool WindowDecorationManager::IsDragging() const noexcept
{
    return drag_.active;
}

void WindowDecorationManager::UpdateDragMotion(double global_x, double global_y,
                                               const contracts::ThemeSnapshot *theme)
{
    if (!drag_.active || !server_) {
        return;
    }
    WlrXdgView *target = server_->FindChromeDragTarget(drag_.source, global_x, global_y);
    drag_.target = target;
    if (!target) {
        HideDragPreview();
        return;
    }

    drag_.zone = ComputeDropZone(*target, global_x, global_y);
    UpdateDragPreviewGeometry(DropPreviewRect(*target, drag_.zone), theme);
}

bool WindowDecorationManager::HandlePointerRelease(std::uint32_t button)
{
    if (!drag_.active || (button != BTN_LEFT && button != 1U)) {
        return false;
    }

    WlrXdgView *src = drag_.source;
    WlrXdgView *tgt = drag_.target;
    const auto zone = drag_.zone;
    CancelDrag();
    if (src && tgt && src != tgt && server_) {
        server_->CommitChromeDrag(src, tgt, zone);
    }
    return true;
}

void WindowDecorationManager::CancelDrag()
{
    drag_.active = false;
    drag_.source = nullptr;
    drag_.target = nullptr;
    HideDragPreview();
}

void WindowDecorationManager::EnsureDragPreviewNodes()
{
    if (drag_.preview_tree || !server_) {
        return;
    }
    auto *parent = server_->ChromeOverlayParentTree();
    if (!parent) {
        return;
    }
    drag_.preview_tree = wlr_scene_tree_create(parent);
    if (!drag_.preview_tree) {
        return;
    }
    const float zero[4] = {0, 0, 0, 0};
    drag_.preview_fill = wlr_scene_rect_create(drag_.preview_tree, 1, 1, zero);
    drag_.preview_top = wlr_scene_rect_create(drag_.preview_tree, 1, 2, zero);
    drag_.preview_bottom = wlr_scene_rect_create(drag_.preview_tree, 1, 2, zero);
    drag_.preview_left = wlr_scene_rect_create(drag_.preview_tree, 2, 1, zero);
    drag_.preview_right = wlr_scene_rect_create(drag_.preview_tree, 2, 1, zero);
    wlr_scene_node_set_enabled(&drag_.preview_tree->node, false);
}

void WindowDecorationManager::HideDragPreview()
{
    if (drag_.preview_tree) {
        wlr_scene_node_set_enabled(&drag_.preview_tree->node, false);
    }
}

void WindowDecorationManager::UpdateDragPreviewGeometry(const contracts::LogicalRect &rect,
                                                        const contracts::ThemeSnapshot *theme)
{
    EnsureDragPreviewNodes();
    if (!drag_.preview_tree) {
        return;
    }

    const int x = static_cast<int>(std::lround(rect.x)) + 4;
    const int y = static_cast<int>(std::lround(rect.y)) + 4;
    const int w = std::max(8, static_cast<int>(std::lround(rect.width)) - 8);
    const int h = std::max(8, static_cast<int>(std::lround(rect.height)) - 8);
    constexpr int kBorder = 2;

    const contracts::Color accent = ReadThemeColor(theme, "accent", {131, 185, 255, 210});
    const contracts::Color fill_col{accent.r, accent.g, accent.b, 52};
    const auto fill = ColorToFloat4(fill_col);
    const auto border = ColorToFloat4(accent);

    wlr_scene_node_set_position(&drag_.preview_tree->node, x, y);
    wlr_scene_rect_set_color(drag_.preview_fill, fill.data());
    wlr_scene_rect_set_size(drag_.preview_fill, w, h);
    wlr_scene_node_set_position(&drag_.preview_fill->node, 0, 0);

    wlr_scene_rect_set_color(drag_.preview_top, border.data());
    wlr_scene_rect_set_size(drag_.preview_top, w, kBorder);
    wlr_scene_node_set_position(&drag_.preview_top->node, 0, 0);

    wlr_scene_rect_set_color(drag_.preview_bottom, border.data());
    wlr_scene_rect_set_size(drag_.preview_bottom, w, kBorder);
    wlr_scene_node_set_position(&drag_.preview_bottom->node, 0, h - kBorder);

    wlr_scene_rect_set_color(drag_.preview_left, border.data());
    wlr_scene_rect_set_size(drag_.preview_left, kBorder, h);
    wlr_scene_node_set_position(&drag_.preview_left->node, 0, 0);

    wlr_scene_rect_set_color(drag_.preview_right, border.data());
    wlr_scene_rect_set_size(drag_.preview_right, kBorder, h);
    wlr_scene_node_set_position(&drag_.preview_right->node, w - kBorder, 0);

    wlr_scene_node_set_enabled(&drag_.preview_tree->node, true);
    wlr_scene_node_raise_to_top(&drag_.preview_tree->node);
}

} // namespace prism::wm
