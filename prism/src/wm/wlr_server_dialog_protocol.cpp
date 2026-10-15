#include "wlr_server_internal.hpp"

#include "xdg-dialog-v1-server.h"

#include <new>

namespace prism::wm {
XdgDialogManager::XdgDialogManager(WlrServer *server) : server_(server)
{
    global_ = wl_global_create(server->GetDisplay(), &xdg_wm_dialog_v1_interface, 1, this, Bind);
}

XdgDialogManager::~XdgDialogManager()
{
    while (!dialogs_.empty()) {
        wl_resource_destroy(dialogs_.back()->resource);
    }
    if (global_) {
        wl_global_destroy(global_);
    }
}

bool XdgDialogManager::Ready() const
{
    return global_ != nullptr;
}

void XdgDialogManager::Attach(WlrXdgView *view)
{
    for (const auto &dialog : dialogs_) {
        if (dialog->toplevel == view->toplevel) {
            Update(dialog.get(), true);
            return;
        }
    }
}

XdgDialogManager::Dialog::~Dialog()
{
    wl_list_remove(&destroy.link);
}

void XdgDialogManager::Bind(wl_client *client, void *data, std::uint32_t version, std::uint32_t id)
{
    static const struct xdg_wm_dialog_v1_interface implementation{Destroy, GetDialog};
    auto *resource =
        wl_resource_create(client, &xdg_wm_dialog_v1_interface, std::min(version, 1u), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }

    wl_resource_set_implementation(resource, &implementation, data, nullptr);
}

void XdgDialogManager::Destroy(wl_client *, wl_resource *resource)
{
    wl_resource_destroy(resource);
}

void XdgDialogManager::GetDialog(wl_client *client, wl_resource *manager_resource, std::uint32_t id,
                                 wl_resource *toplevel_resource)
{
    auto *manager = static_cast<XdgDialogManager *>(wl_resource_get_user_data(manager_resource));
    auto *toplevel = wlr_xdg_toplevel_from_resource(toplevel_resource);
    if (toplevel && wl_resource_get_client(toplevel->base->surface->resource) != client) {
        wl_client_post_implementation_error(client, "Dialog toplevel belongs to another client");
        return;
    }
    const auto duplicate = std::find_if(
        manager->dialogs_.begin(), manager->dialogs_.end(),
        [toplevel](const auto &item) { return toplevel && item->toplevel == toplevel; });
    if (duplicate != manager->dialogs_.end()) {
        wl_resource_post_error(manager_resource, XDG_WM_DIALOG_V1_ERROR_ALREADY_USED,
                               "The toplevel already has a dialog object");
        return;
    }

    try {
        auto dialog = std::make_unique<Dialog>();
        wl_list_init(&dialog->destroy.link);
        dialog->manager = manager;
        dialog->toplevel = toplevel;
        auto *record = dialog.get();
        manager->dialogs_.push_back(std::move(dialog));
        record->resource = wl_resource_create(client, &xdg_dialog_v1_interface, 1, id);
        if (!record->resource) {
            manager->dialogs_.pop_back();
            wl_client_post_no_memory(client);
            return;
        }

        static const struct xdg_dialog_v1_interface implementation{Destroy, SetModal, UnsetModal};
        wl_resource_set_implementation(record->resource, &implementation, record, ResourceGone);
        if (toplevel) {
            record->destroy.notify = ToplevelGone;
            wl_signal_add(&toplevel->events.destroy, &record->destroy);
        }
        manager->Update(record, true);
    } catch (const std::bad_alloc &) {
        wl_client_post_no_memory(client);
    }
}

void XdgDialogManager::SetModal(wl_client *, wl_resource *resource)
{
    auto *dialog = static_cast<Dialog *>(wl_resource_get_user_data(resource));
    dialog->modal = true;
    dialog->manager->Update(dialog, true);
}

void XdgDialogManager::UnsetModal(wl_client *, wl_resource *resource)
{
    auto *dialog = static_cast<Dialog *>(wl_resource_get_user_data(resource));
    dialog->modal = false;
    dialog->manager->Update(dialog, true);
}

void XdgDialogManager::ResourceGone(wl_resource *resource)
{
    auto *dialog = static_cast<Dialog *>(wl_resource_get_user_data(resource));
    auto *manager = dialog->manager;
    manager->Update(dialog, false);
    std::erase_if(manager->dialogs_, [dialog](const auto &item) { return item.get() == dialog; });
}

void XdgDialogManager::ToplevelGone(wl_listener *listener, void *)
{
    auto *dialog = WlContainerOf<Dialog>(listener, offsetof(Dialog, destroy));
    dialog->toplevel = nullptr;
    wl_list_remove(&dialog->destroy.link);
    wl_list_init(&dialog->destroy.link);
}

void XdgDialogManager::Update(Dialog *dialog, bool attached)
{
    if (!dialog->toplevel) {
        return;
    }
    auto *view = server_->XdgOwner(dialog->toplevel->base->surface);
    if (!view) {
        return;
    }

    view->dialog_hint = attached;
    view->modal_hint = attached && dialog->modal;
    server_->HandleXdgParentChanged(view);
}
} // namespace prism::wm
