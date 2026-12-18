#include "client_application_p.hpp"
#include "prism/runtime/owner_task_panel.hpp"
#include "prism/runtime/region_transaction.hpp"

namespace prism::sdk {
std::optional<runtime::TaskIdentity>
ClientApplication::Impl::QueueOwnerTask(runtime::BindingValues values)
{
    if (!owner_tasks) {
        owner_tasks = std::make_unique<runtime::TaskSession>(runtime::IssueTaskOwnerId());
    }
    const auto identity = owner_tasks->Begin();
    if (!identity) {
        return std::nullopt;
    }
    try {
        UpdateOwnerTaskProjection();
        pending_owner_task->bindings = std::move(values);
    } catch (...) {
        owner_tasks->Cancel(*identity, runtime::TaskCancelReason::ScopeUnavailable);
        RevokeOwnerTaskScope();
        owner_tasks->TakeTerminal();
        throw;
    }
    return identity;
}

void ClientApplication::Impl::UpdateOwnerTaskProjection(bool refresh_scope)
{
    if (pending_owner_task || !scene || !owner_tasks || (!owner_confirmation && !owner_file_view)) {
        return;
    }
    const auto active = owner_tasks->Active();
    if (!active) {
        return;
    }

    const bool close_gate = refresh_scope || !owner_task_scope;
    if (close_gate) {
        // Reject old submitted pictures while a new projection is pending. Closing
        // the existing scope gate also cancels streams begun on its older controls.
        if (owner_task_scope) {
            scene->SetOwnerModalInputReady(owner_task_scope->token, false);
            InvalidateOwnerTaskPresentation(
                runtime::TaskPresentationInterruptReason::GeometryChanged);
        }
        owner_tasks->Reprepare(active->identity);
    }
    pending_owner_task.emplace();
    pending_owner_task->identity = active->identity;
    pending_owner_task->ui = installed_ui;
    pending_owner_task->refresh_scope = close_gate;
    pending_owner_task->bindings = owner_task_bindings;
}

bool ClientApplication::Impl::AdvanceTaskProjection(PendingOwnerTask &pending)
{
    using Phase = PendingOwnerTask::Phase;
    auto &candidate = *pending.preparation;
    while (owner_turn_nodes < config.install_limits.nodes_per_turn &&
           std::chrono::steady_clock::now() < owner_turn_deadline) {
        const auto available = config.install_limits.nodes_per_turn - owner_turn_nodes;
        const auto before = candidate.CompletedWork();
        switch (pending.phase) {
        case Phase::Construct:
            if (!scene->AdvanceRegions(candidate, available, owner_turn_deadline)) {
                owner_turn_nodes += candidate.CompletedWork() - before;
                return false;
            }
            pending.phase = Phase::InitialStart;
            break;
        case Phase::InitialStart:
        case Phase::FinalStart:
            candidate.BeginLayout(*scene, pending.values);
            pending.phase =
                pending.phase == Phase::InitialStart ? Phase::InitialLayout : Phase::FinalLayout;
            break;
        case Phase::InitialLayout:
        case Phase::FinalLayout:
            if (!candidate.AdvanceLayout(*scene, available, owner_turn_deadline)) {
                owner_turn_nodes += candidate.CompletedWork() - before;
                return false;
            }
            pending.phase =
                pending.phase == Phase::InitialLayout ? Phase::Text : Phase::ValidationStart;
            break;
        case Phase::Text:
            if (owner_confirmation) {
                ProjectOwnerConfirmation(pending);
            } else {
                ProjectOwnerFilePanel(pending);
            }
            pending.phase = Phase::FinalStart;
            break;
        case Phase::ValidationStart:
            candidate.BeginValidation(*scene, pending.values);
            pending.phase = Phase::Validation;
            break;
        case Phase::Validation:
            if (!candidate.AdvanceValidation(*scene, available, owner_turn_deadline)) {
                owner_turn_nodes += candidate.CompletedWork() - before;
                return false;
            }
            pending.phase = Phase::Ready;
            break;
        case Phase::Ready:
            return true;
        }
        const auto used = candidate.CompletedWork() - before;
        owner_turn_nodes += used ? used : 1;
    }
    return false;
}

void ClientApplication::Impl::AdvanceOwnerTask()
{
    if (!pending_owner_task || closed || failed) {
        return;
    }
    const auto identity = pending_owner_task->identity;
    if (!scene || pending_owner_task->ui != installed_ui) {
        CancelCurrentOwnerTask(runtime::TaskCancelReason::UiReplaced);
        return;
    }
    try {
        EnsureUiWorkBudget();
        if (owner_turn_nodes >= config.install_limits.nodes_per_turn ||
            std::chrono::steady_clock::now() >= owner_turn_deadline) {
            return;
        }
        auto &pending = *pending_owner_task;
        if (pending.preparation && !scene->IsCurrent(*pending.preparation)) {
            pending.preparation.reset();
        }
        if (!pending.preparation) {
            pending.phase = PendingOwnerTask::Phase::Construct;
            pending.values = binding_values;
            for (const auto &[key, value] : OwnerPanelDefaults()) {
                pending.values.insert_or_assign(key, value);
            }
            for (const auto &[key, value] : owner_feedback_bindings) {
                pending.values.insert_or_assign(key, value);
            }
            for (const auto &[key, value] : pending.bindings) {
                pending.values.insert_or_assign(key, value);
            }
            pending.preparation = scene->PrepareBindings(pending.values);
        }
        if (!AdvanceTaskProjection(pending)) {
            return;
        }
        // Prepare the owned binding publication before changing the live scene.
        for (auto &[key, value] : pending.bindings) {
            value = pending.values.at(key);
        }
        if (!scene->CommitRegions(*pending.preparation, pending.values)) {
            // Live layout/input may change without a transaction revision.
            pending.preparation.reset();
            return;
        }
        owner_task_bindings.swap(pending.bindings);
        const bool published =
            !owner_task_scope ? OpenOwnerTaskScope(identity, runtime::kOwnerTaskPanelRegion)
            : pending.refresh_scope
                ? RefreshOwnerTaskScope(identity)
                : (owner_task_scope->identity == identity && owner_task_scope->ui == installed_ui);
        if (!published) {
            throw std::runtime_error("Task modal publication failed");
        }
        pending_owner_task.reset();
    } catch (const std::exception &) {
        if (owner_tasks->Fail(identity, {runtime::TaskFailureCode::PreparationFailed,
                                         "Task projection preparation or publication failed"})) {
            RevokeOwnerTaskScope();
            PublishOwnerTaskChange();
        }
        return;
    }
    PublishOwnerTaskChange();
}
} // namespace prism::sdk
