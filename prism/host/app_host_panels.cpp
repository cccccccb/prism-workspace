#include "app_host_p.hpp"

namespace prism::sdk {
using namespace host_detail;

bool AppHost::Impl::StartSharedPanel(SharedPanel panel)
{
    auto &state = shared_panels.at(static_cast<std::size_t>(panel));
    if (state.required) {
        return true;
    }
    const auto root = config.system_ui_root.empty() ? DefaultSharedUiRoot() : config.system_ui_root;
    state.loader = std::make_unique<runtime::MasterLoadSession>(scheduler);
    const auto result =
        state.loader->Submit({ui.master_load, SharedPanelFrontendRequest(root, panel), root});
    if (result != runtime::LoadSubmitResult::Accepted) {
        return MasterPreparationFailed(contracts::LaunchError::RuntimeFailed,
                                       "Cannot queue shared panel preparation");
    }
    state.required = true;
    return true;
}

void AppHost::Impl::TakeSharedPanels()
{
    try {
        for (auto &state : shared_panels) {
            if (!state.loader) {
                continue;
            }
            if (auto completion = state.loader->TakeCompletion()) {
                if (completion->load != ui.master_load || failed || closed) {
                    continue;
                }
                state.diagnostic = std::move(completion->diagnostic);
                state.prepared = std::move(completion->prepared);
                if (!state.diagnostic && !state.prepared) {
                    state.diagnostic = runtime::LoadDiagnostic{
                        runtime::LoadStage::Semantic, {}, 0, "Missing shared panel publication"};
                }
                state.loader->Stop();
                state.loader.reset();
            }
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

bool AppHost::Impl::InstallSharedPanels()
{
    for (auto &state : shared_panels) {
        if (!state.required || state.installed) {
            continue;
        }
        if (state.diagnostic) {
            ui.master_diagnostic = state.diagnostic;
            Fail(contracts::LaunchError::RuntimeFailed, UiFailureDetail(*state.diagnostic));
            return false;
        }
        if (!state.prepared) {
            return false;
        }
    }
    for (std::size_t i = 0; i < shared_panels.size(); ++i) {
        auto &state = shared_panels[i];
        if (!state.required || state.installed) {
            continue;
        }
        bool installed = false;
        switch (static_cast<SharedPanel>(i)) {
        case SharedPanel::Feedback:
            installed = frontend->ConfigureOwnerFeedbackPanel(*state.prepared);
            break;
        case SharedPanel::Task:
            installed = frontend->ConfigureOwnerTaskPanel(*state.prepared);
            break;
        case SharedPanel::File:
            installed = frontend->ConfigureOwnerFilePanel(*state.prepared);
            break;
        }
        if (!installed) {
            ui.master_diagnostic =
                runtime::LoadDiagnostic{runtime::LoadStage::Install, state.prepared->Source(), 0,
                                        "Shared panel template validation failed"};
            Fail(contracts::LaunchError::RuntimeFailed, UiFailureDetail(*ui.master_diagnostic));
            return false;
        }
        state.installed = true;
        state.prepared.reset();
    }
    return true;
}

void AppHost::Impl::StopSharedPanels()
{
    for (auto &state : shared_panels) {
        if (state.loader) {
            state.loader->Stop();
        }
        state.loader.reset();
        state.prepared.reset();
        state.diagnostic.reset();
    }
}
} // namespace prism::sdk
