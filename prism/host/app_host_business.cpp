#include "app_host_p.hpp"
#include "prism/theme/motion_compiler.hpp"

namespace prism::sdk {
using namespace host_detail;

bool AppHost::Impl::SetBinding(std::string_view key, runtime::PropertyValue value)
{
    if (installed_plan && !installed_plan->legacy) {
        const auto declaration =
            std::find_if(installed_plan->bindings.begin(), installed_plan->bindings.end(),
                         [&](const runtime::LoadBinding &binding) { return binding.name == key; });
        if (declaration == installed_plan->bindings.end() ||
            !MatchesBinding(declaration->type, value)) {
            return false;
        }
        if (mounted_bindings.contains(key) && !frontend->SetBinding(key, value)) {
            return false;
        }
        bindings.insert_or_assign(std::string(key), std::move(value));
        return true;
    }
    return frontend->SetBinding(key, std::move(value));
}

std::uint64_t AppHost::Impl::LaunchApplication(std::string_view app_id)
{
    if (config.launch_app) {
        return config.launch_app(app_id);
    }
    if (!launches) {
        launches = std::make_unique<LaunchClient>();
    }
    return launches->Launch(std::string(app_id));
}

std::uint64_t AppHost::Impl::SubscribeInstances()
{
    if (config.subscribe_instances) {
        return config.subscribe_instances();
    }
    if (!launches) {
        launches = std::make_unique<LaunchClient>();
    }
    return launches->SubscribeInstances();
}

std::uint64_t AppHost::Impl::SelectTheme(std::string_view id)
{
    if (config.select_theme) {
        return config.select_theme(id);
    }
    if (!launches) {
        launches = std::make_unique<LaunchClient>();
    }
    return launches->SelectTheme(std::string(id));
}

std::uint64_t AppHost::Impl::SelectColorScheme(std::string_view scheme)
{
    if (config.select_color_scheme) {
        return config.select_color_scheme(scheme);
    }
    if (!launches) {
        launches = std::make_unique<LaunchClient>();
    }
    return launches->SelectTheme({}, std::string(scheme));
}

bool AppHost::Impl::HandleCloseRequested()
{
    return !business || business->RequestClose();
}

void AppHost::Impl::AdvanceCloseDecision()
{
    if (!business || failed || closed) {
        return;
    }
    const auto decision = business->ConsumeCloseDecision();
    if (!decision) {
        return;
    }

    business_progress = true;
    if (*decision && !frontend->AcceptClose()) {
        Fail(contracts::LaunchError::RuntimeFailed, "Accepted close command unavailable");
    }
}

void AppHost::Impl::HandleControlValue(const runtime::ControlEdit &edit)
{
    if (lumen && lumen->HandleControlValue(edit, business.get())) {
        return;
    }

    if (business) {
        business->ControlValue(edit);
    }
}

void AppHost::Impl::HandleTextEdit(const runtime::TextEdit &edit)
{
    if (lumen && lumen->HandleTextEdit(edit, business.get())) {
        return;
    }

    if (business) {
        business->TextEdit(edit.action, edit.text);
    }
}

void AppHost::Impl::HandleAction(const runtime::Activation &activation)
{
    if (lumen && lumen->HandleEvent(activation.event, business.get())) {
        return;
    }

    if (business) {
        business->Action(activation.action);
    }
}

void AppHost::Impl::HandleHover(const runtime::EventBinding &binding)
{
    if (lumen) {
        lumen->HandleEvent(binding, business.get());
    }
}

bool AppHost::Impl::TogglePopup(std::string_view popup_for)
{
    if (!frontend) {
        return false;
    }

    if (popup_for.empty()) {
        return frontend->ClosePopup();
    }

    return frontend->TogglePopup(popup_for);
}

bool AppHost::Impl::OpenPopupAt(std::string_view popup_for, double x, double y)
{
    if (!frontend || popup_for.empty()) {
        return false;
    }
    return frontend->OpenPopupAt(popup_for, x, y);
}

std::string AppHost::Impl::ExportParentWindow() const
{
    if (!frontend) {
        return {};
    }
    return frontend->ExportParentWindow();
}

bool AppHost::Impl::AttachDecoration(std::uint64_t node_id)
{
    return decorations && decorations->Attach(node_id);
}

bool AppHost::Impl::DetachDecoration(std::uint64_t node_id)
{
    return decorations && decorations->Detach(node_id);
}

bool AppHost::Impl::SetDecorationSlot(std::uint64_t node_id, std::string_view slot_name,
                                      DecorationSlotValue value)
{
    return decorations && decorations->SetSlot(node_id, slot_name, std::move(value));
}

bool AppHost::Impl::StartDecorationMove(std::uint64_t node_id, std::uint32_t serial)
{
    return decorations && decorations->StartMove(node_id, serial);
}

bool AppHost::Impl::SetSurfaceAnchorBindings(std::vector<contracts::SurfaceAnchorBinding> bindings)
{
    return frontend && frontend->SetSurfaceAnchorBindings(std::move(bindings));
}

void AppHost::Impl::HandleGesture(const contracts::GestureEvent &event)
{
    if (business) {
        business->Gesture(event);
    }
}

void AppHost::Impl::PrepareBusiness()
{
    // Spawn business work threads AFTER ApplySandbox so every submit_work thread
    // inherits the irreversible Landlock domain from the main thread.
    business_scheduler =
        std::make_shared<runtime::TaskScheduler>(config.task_budget, config.task_workers);
    prepared_business = std::make_unique<ModuleSession>(
        package->module, package->manifest.app_id, config.instance.value,
        std::bind_front(&Impl::SetBinding, this), std::bind_front(&Impl::LaunchApplication, this),
        std::bind_front(&Impl::SubscribeInstances, this), std::bind_front(&Impl::SelectTheme, this),
        std::bind_front(&Impl::SelectColorScheme, this), business_scheduler, config.module_limits,
        package->assets, config.subscribe_layout, config.submit_layout_control);
    prepared_business->SetPopupToggleSink(std::bind_front(&Impl::TogglePopup, this));
    prepared_business->SetPopupOpenAtSink(std::bind_front(&Impl::OpenPopupAt, this));
    prepared_business->SetParentWindowExportSink(std::bind_front(&Impl::ExportParentWindow, this));
    prepared_business->SetWorkspaceCommandSink(config.submit_workspace_command);
    prepared_business->SetDecorationSinks(std::bind_front(&Impl::AttachDecoration, this),
                                          std::bind_front(&Impl::DetachDecoration, this),
                                          std::bind_front(&Impl::SetDecorationSlot, this),
                                          std::bind_front(&Impl::StartDecorationMove, this));
    prepared_business->SetSurfaceAnchorBindingsSink(
        std::bind_front(&Impl::SetSurfaceAnchorBindings, this));
}

bool AppHost::Impl::StartBusiness()
{
    business = std::move(prepared_business);
    const bool started = business->Start();
    startup.module_load_us = business->LoadDurationNs() / 1000;
    startup.module_create_us = business->CreateDurationNs() / 1000;
    if (!started) {
        return Fail(contracts::LaunchError::RuntimeFailed, business->StartDiagnostic());
    }

    frontend->OnCloseRequested(std::bind_front(&Impl::HandleCloseRequested, this));
    frontend->OnControlValue(std::bind_front(&Impl::HandleControlValue, this));
    frontend->OnTextEdit(std::bind_front(&Impl::HandleTextEdit, this));
    frontend->OnAction(std::bind_front(&Impl::HandleAction, this));
    frontend->OnHover(std::bind_front(&Impl::HandleHover, this));
    frontend->OnGesture(std::bind_front(&Impl::HandleGesture, this));

    if (config.initial_theme) {
        const auto &theme = *config.initial_theme;
        business->Deliver(contracts::ThemeEvent{0,
                                                theme.generation,
                                                contracts::ThemeStatus::Current,
                                                theme.id,
                                                theme.name,
                                                {},
                                                theme.color_scheme,
                                                theme.motion.id,
                                                {}});
    }
    return true;
}

void AppHost::Impl::DispatchBusinessWork()
{
    if (!business || business_work_dispatched || failed || closed) {
        return;
    }
    business_work_dispatched = true;
    business_progress |= business->DispatchWork() != 0;
    Observe();
}

void AppHost::Impl::DrainLaunches()
{
    if (!launches || !business) {
        return;
    }
    for (const auto &event : launches->Pump(0)) {
        business->Deliver(event);
    }
    for (const auto &event : launches->TakeInstanceUpdates()) {
        business->Deliver(event);
    }
    for (const auto &event : launches->TakeThemeEvents()) {
        if (event.status != contracts::ThemeStatus::Rejected) {
            std::string diagnostic;
            bool applied = false;
            try {
                auto loaded = theme::LoadThemeFromRoots(theme::DefaultThemeSearchRoots(), event.id,
                                                        event.generation, event.color_scheme);
                if (!event.motion_id.empty() && loaded.motion.id != event.motion_id) {
                    loaded.motion = theme::LoadMotionFromRoots(theme::DefaultMotionSearchRoots(),
                                                               event.motion_id);
                    contracts::ValidateTheme(loaded);
                }
                applied = owner->ApplyTheme(std::move(loaded), &diagnostic);
            } catch (const std::exception &error) {
                diagnostic = error.what();
            }
            if (!applied) {
                business->Deliver(contracts::ThemeEvent{
                    event.request, owner->ThemeGeneration(), contracts::ThemeStatus::Rejected,
                    event.id, event.name, std::move(diagnostic), event.color_scheme,
                    event.motion_id, event.motion_override});
                continue;
            }
        }
        business->Deliver(event);
    }
    if (launches->Connected()) {
        launch_disconnected = false;
    } else if (!launch_disconnected) {
        launch_disconnected = true;
        business->Disconnected();
    }
}
} // namespace prism::sdk
