#include "app_host_p.hpp"
#include "prism/runtime/owner_feedback_panel.hpp"
#include "prism/runtime/owner_task_panel.hpp"

namespace prism::sdk {
using namespace host_detail;

bool AppHost::Impl::StartMasterPreparation()
{
    if (ui.master_load.owner || master_preparation_failure || failed || closed) {
        return !failed && !closed;
    }
    if (package->manifest.preview && !preview_installed) {
        return true;
    }

    try {
        ui.master_load = frontend->BeginUiLoad();
        startup.master_queued_ns = MonotonicNs();
        const auto result = master_loader->Submit(
            {ui.master_load, PackageFrontendRequest(*package, package->manifest.master, "master"),
             package->root});
        if (result != runtime::LoadSubmitResult::Accepted) {
            return MasterPreparationFailed(contracts::LaunchError::RuntimeFailed,
                                           "Cannot queue Master preparation");
        }
        return StartSharedPanel(SharedPanel::Feedback);
    } catch (const runtime::LoadFailure &error) {
        return MasterPreparationFailed(contracts::LaunchError::RuntimeFailed,
                                       UiFailureDetail(error.Diagnostic()));
    } catch (const launch::LaunchFailure &error) {
        return MasterPreparationFailed(error.Code(), error.what());
    } catch (const std::exception &error) {
        return MasterPreparationFailed(contracts::LaunchError::RuntimeFailed, error.what());
    }
}

bool AppHost::Impl::MasterPreparationFailed(contracts::LaunchError error, std::string detail)
{
    if (package && package->manifest.preview && !ui.preview_presented && !failed && !closed) {
        // Early CPU failures must not cancel a committed Preview before its
        // first presentation. Release preparation work while that frame lives.
        if (!master_preparation_failure) {
            master_preparation_failure = MasterPreparationFailure{error, std::move(detail)};
            if (master_loader) {
                master_loader->Cancel(ui.master_load);
            }
            master_completion.reset();
            StopSharedPanels();
        }
        return true;
    }

    return Fail(error, std::move(detail));
}

void AppHost::Impl::UiSubmitted(runtime::UiLoadId load)
{
    if (load != ui.preview_load || !package || failed || closed) {
        return;
    }
    ui.preview_submitted = true;
    if (!startup.preview_submitted_ns) {
        startup.preview_submitted_ns = MonotonicNs();
    }
}

void AppHost::Impl::TakeMasterCompletion()
{
    if (!master_loader) {
        return;
    }

    try {
        while (auto completion = master_loader->TakeCompletion()) {
            if (completion->load != ui.master_load || master_preparation_failure || failed ||
                closed) {
                continue;
            }
            ui.read_us = completion->timings.read_us;
            ui.prepare_us = completion->timings.prepare_us;
            ui.master_prepared = completion->prepared.has_value();
            if (ui.master_prepared) {
                startup.master_prepared_ns = MonotonicNs();
            }
            master_completion = std::move(completion);
        }
    } catch (const runtime::LoadFailure &error) {
        MasterPreparationFailed(contracts::LaunchError::RuntimeFailed,
                                UiFailureDetail(error.Diagnostic()));
    } catch (const launch::LaunchFailure &error) {
        MasterPreparationFailed(error.Code(), error.what());
    } catch (const std::exception &error) {
        MasterPreparationFailed(contracts::LaunchError::RuntimeFailed, error.what());
    }
}

bool AppHost::Impl::InstallMaster()
{
    if (failed || closed) {
        return false;
    }
    if (package->manifest.preview && !ui.preview_presented) {
        return true;
    }
    if (master_preparation_failure) {
        const auto failure = std::move(*master_preparation_failure);
        master_preparation_failure.reset();
        return Fail(failure.error, failure.detail);
    }
    if (!master_completion) {
        return true;
    }
    const auto &completion = *master_completion;
    if (completion.diagnostic) {
        ui.master_diagnostic = completion.diagnostic;
        const auto code = completion.diagnostic->stage == runtime::LoadStage::Read
                              ? contracts::LaunchError::InvalidPackage
                              : contracts::LaunchError::RuntimeFailed;
        return Fail(code, UiFailureDetail(*completion.diagnostic));
    }
    if (!completion.prepared) {
        return Fail(contracts::LaunchError::RuntimeFailed, "Missing Master preparation result");
    }

    runtime::LoadDiagnostic diagnostic;
    if (!master_install_started) {
        // Load the module before image installation starts render-thread driver work.
        // Keep create/Ready and all callbacks deferred until Master is committed.
        if (!prepared_business) {
            if (!ApplySandbox(*package, launch::SandboxProfile::App)) {
                return false;
            }
            PrepareBusiness();
            if (prepared_business->SupportsOwnerTasks() &&
                (!StartSharedPanel(SharedPanel::Task) || !StartSharedPanel(SharedPanel::File))) {
                return false;
            }
        }
        if (!InstallSharedPanels()) {
            return !failed;
        }

        ui.master_image_count = completion.prepared->Images().size();
        bindings.clear();
        if (completion.plan) {
            for (const auto &binding : completion.plan->bindings) {
                if (runtime::IsOwnerTaskReservedName(binding.name) ||
                    runtime::IsOwnerFeedbackReservedName(binding.name)) {
                    return Fail(contracts::LaunchError::InvalidPackage,
                                "Reserved framework binding in application Interface");
                }
                bindings.emplace(binding.name, binding.initial);
            }
        }
        if (completion.plan) {
            for (const auto &component : completion.plan->components) {
                if (runtime::IsOwnerTaskReservedName(component.id) ||
                    runtime::IsOwnerFeedbackReservedName(component.id)) {
                    return Fail(contracts::LaunchError::InvalidPackage,
                                "Reserved framework component in application Interface");
                }
            }
        }
        if (!frontend->StartPreparedInstall(completion.load, *completion.prepared, &diagnostic)) {
            ui.master_diagnostic = diagnostic;
            return Fail(contracts::LaunchError::RuntimeFailed, UiFailureDetail(diagnostic));
        }
        master_install_started = true;
    }
    if (install_advanced) {
        return true;
    }
    install_advanced = true;
    const auto state = frontend->AdvanceUiInstall(bindings, &diagnostic);
    if (state == runtime::UiInstallState::Pending) {
        return true;
    }
    if (state != runtime::UiInstallState::Committed) {
        ui.master_diagnostic = diagnostic;
        return Fail(contracts::LaunchError::RuntimeFailed, UiFailureDetail(diagnostic));
    }

    ui.master_images_ready = true;
    ui.master_installed = true;
    startup.master_installed_ns = MonotonicNs();
    installed_plan = completion.plan;
    CollectBindings(completion.prepared->Root(), mounted_bindings);
    master_completion.reset();
    if (!window_open) {
        window_open = true;
        if (!frontend->HasPresentationFeedback()) {
            return Fail(contracts::LaunchError::PresentationFailed,
                        "Compositor lacks presentation-time");
        }
        Event(contracts::LaunchMilestone::RuntimeReady);
    }

    // Quick lifecycle entry stays on the owner. Modules submit preparation work
    // through the Host ABI and receive its result on a later owner turn.
    return StartBusiness();
}
} // namespace prism::sdk
