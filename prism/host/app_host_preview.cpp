#include "app_host_p.hpp"

namespace prism::sdk {
using namespace host_detail;

void AppHost::Impl::TakePreviewCompletion()
{
    if (!preview_loader || preview_completion || ui.preview_submitted) {
        return;
    }
    if (auto result = preview_loader->TakeCompletion()) {
        if (result->load == ui.preview_load && !failed && !closed) {
            startup.preview_prepare_us = result->timings.prepare_us;
            preview_completion = std::move(result);
        }

        // Preview is a one-shot compilation. The published value retains its
        // own inputs through installation; its channel must no longer watch
        // shared scheduler capacity while Master and deferred work continue.
        preview_loader->Stop();
        preview_loader.reset();
    }
}

bool AppHost::Impl::InstallPreview()
{
    if (!preview_completion) {
        return true;
    }
    const auto &completion = *preview_completion;
    if (completion.diagnostic) {
        return Fail(contracts::LaunchError::InvalidPackage,
                    UiFailureDetail(*completion.diagnostic));
    }
    if (!completion.prepared) {
        return Fail(contracts::LaunchError::RuntimeFailed, "Missing Preview preparation");
    }
    runtime::LoadDiagnostic diagnostic;
    if (!preview_install_started) {
        if (!frontend->StartPreparedInstall(completion.load, *completion.prepared, &diagnostic)) {
            return Fail(contracts::LaunchError::RuntimeFailed, UiFailureDetail(diagnostic));
        }
        preview_install_started = true;
    }
    if (install_advanced) {
        return true;
    }
    install_advanced = true;
    const auto state = frontend->AdvanceUiInstall({}, &diagnostic);
    if (state == runtime::UiInstallState::Pending) {
        return true;
    }
    if (state != runtime::UiInstallState::Committed) {
        return Fail(contracts::LaunchError::RuntimeFailed, UiFailureDetail(diagnostic));
    }
    preview_completion.reset();
    preview_installed = true;
    startup.preview_installed_ns = MonotonicNs();
    window_open = true;
    if (!frontend->HasPresentationFeedback()) {
        return Fail(contracts::LaunchError::PresentationFailed,
                    "Compositor lacks presentation-time");
    }
    Event(contracts::LaunchMilestone::RuntimeReady);

    // BeginUiLoad retires staged candidates. Start the next generation only
    // after the Preview transaction has committed and owns its live resources.
    // Its pixels remain installed while the new CPU preparation runs.
    return StartMasterPreparation();
}
} // namespace prism::sdk
