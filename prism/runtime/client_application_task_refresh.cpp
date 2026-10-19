#include "client_application_p.hpp"

namespace prism::sdk {
bool ClientApplication::Impl::RefreshOwnerTaskScope(runtime::TaskIdentity identity)
{
    if (!owner_task_scope || owner_task_scope->identity != identity ||
        owner_task_scope->ui != installed_ui) {
        return false;
    }
    const auto token = scene->RefreshOwnerModal(owner_task_scope->token);
    if (!token) {
        return false;
    }
    owner_task_scope->token = *token;
    return owner_task_presentation.Reproject(owner_task_scope->presentation, *token,
                                             scene->OwnerModalEpoch(), owner_task_scope->root);
}

bool ClientApplication::RefreshOwnerTask(runtime::TaskIdentity identity)
{
    auto &app = *impl_;
    app.ReconcileOwnerTask();
    const auto active = ActiveOwnerTask();
    if (app.closed || app.failed || !active || active->identity != identity || !app.scene) {
        return false;
    }
    if (app.owner_confirmation || app.owner_file_view) {
        app.pending_owner_task.reset();
        app.UpdateOwnerTaskProjection();
        return app.pending_owner_task.has_value();
    }

    app.scene->ResolveLayout();
    if (!app.RefreshOwnerTaskScope(identity)) {
        app.owner_tasks->Fail(identity, {runtime::TaskFailureCode::PreparationFailed,
                                         "Task input projection could not be refreshed"});
        app.RevokeOwnerTaskScope();
        app.PublishOwnerTaskChange();
        return false;
    }
    app.owner_tasks->Reprepare(identity);
    app.PublishOwnerTaskChange();
    return app.owner_task_scope && app.owner_task_scope->identity == identity;
}
} // namespace prism::sdk
