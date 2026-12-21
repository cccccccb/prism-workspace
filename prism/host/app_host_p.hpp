#pragma once
#include "app_host_inspect_p.hpp"
#include "app_host_lumen_p.hpp"
#include "file_task_state_p.hpp"
#include "prism/host/event_wait.hpp"
#include "prism/launch/error.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include "prism/runtime/image_resources.hpp"
#include "prism/runtime/master_load_session.hpp"
#include "prism/sdk/app_host.hpp"
#include "prism/sdk/client_application.hpp"
#include "prism/sdk/launch_client.hpp"
#include "prism/sdk/module_session.hpp"
#include "prism/sdk/package_frontend.hpp"
#include "prism/sdk/shared_frontend.hpp"
#include "prism/theme/compiler.hpp"
#include <array>
#include <cerrno>
#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <unistd.h>
#include <vector>

namespace prism::sdk {
namespace host_detail {
std::string UiFailureDetail(const runtime::LoadDiagnostic &);
bool CallerInputReady(std::span<const pollfd>);
void CollectBindings(const runtime::PreparedNode &, std::set<std::string, std::less<>> &);
bool MatchesBinding(runtime::LoadBindingType, const runtime::PropertyValue &);

class DurationTimer {
public:
    explicit DurationTimer(std::uint64_t &microseconds)
        : value_(microseconds), start_(MonotonicNs())
    {
    }

    ~DurationTimer()
    {
        value_ = (MonotonicNs() - start_) / 1000;
    }

private:
    std::uint64_t &value_;
    std::uint64_t start_;
};

class PumpProcessingTimer {
public:
    PumpProcessingTimer(HostStartupStats &, const ClientApplication &,
                        const runtime::PollWaitStats &);
    ~PumpProcessingTimer();

private:
    HostStartupStats &stats_;
    const ClientApplication &frontend_;
    const runtime::PollWaitStats &host_wait_;
    runtime::PollWaitStats wait_start_;
    std::uint64_t start_ns_;
    std::optional<std::uint64_t> cpu_start_ns_;
};
} // namespace host_detail

struct AppHost::Impl {
    explicit Impl(HostConfig value) : config(std::move(value))
    {
    }

    HostConfig config;
    std::unique_ptr<ClientApplication> frontend;
    std::unique_ptr<AppHostLumenController> lumen;
    std::unique_ptr<AppHostInspectServer> inspect_server;
    std::unique_ptr<ModuleSession> business;
    std::unique_ptr<ModuleSession> prepared_business;
    std::unique_ptr<LaunchClient> launches;
    std::optional<launch::AppPackage> package;
    std::shared_ptr<runtime::TaskScheduler> scheduler;
    std::shared_ptr<runtime::TaskScheduler> business_scheduler;
    bool sandbox_applied{};
    std::unique_ptr<runtime::MasterLoadSession> master_loader, preview_loader;
    std::optional<runtime::MasterLoadCompletion> preview_completion;
    bool preview_install_started{}, preview_installed{};
    std::optional<runtime::MasterLoadCompletion> master_completion;
    bool master_install_started{}, install_advanced{};
    bool business_work_dispatched{}, business_progress{};
    bool driver_preparation_attempted{}, driver_preparation_ready{};

    struct MasterPreparationFailure {
        contracts::LaunchError error;
        std::string detail;
    };

    std::optional<MasterPreparationFailure> master_preparation_failure;

    struct SharedPanelState {
        std::unique_ptr<runtime::MasterLoadSession> loader;
        std::optional<runtime::PreparedComponent> prepared;
        std::optional<runtime::LoadDiagnostic> diagnostic;
        bool required{}, installed{};
    };

    std::array<SharedPanelState, 3> shared_panels;

    struct OwnerTaskBinding {
        contracts::OwnerTaskRequest request;
        std::optional<runtime::TaskIdentity> identity;
        std::uint32_t choice{};
        bool cancel_requested{};
        std::optional<OwnerFileState> file;
        std::string file_path;
        bool overwrite_approved{};
    };

    std::optional<OwnerTaskBinding> owner_task;
    bool owner_task_delivered{};
    bool owner_feedback_delivered{};
    std::unique_ptr<runtime::FileTaskModel> file_model;
    std::shared_ptr<const runtime::LoadPlan> installed_plan;
    runtime::BindingValues bindings;
    std::set<std::string, std::less<>> mounted_bindings;
    std::map<std::string, runtime::PreparedComponent, std::less<>> pending_regions;
    std::set<std::string, std::less<>> installed_regions, rejected_regions;
    std::vector<runtime::PreparedRegion> installing_regions;
    std::vector<runtime::LoadDiagnostic> region_diagnostics;
    std::size_t region_batch_limit{4};
    HostUiState ui;
    HostStartupStats startup;
    runtime::PollWaitStats wait_stats;
    std::uint64_t startup_deadline{};
    bool deferred_presentation{};
    bool configured{}, presented{}, ready{}, failed{}, bound_once{}, launch_disconnected{};
    bool window_open{}, closed{};

    void Event(contracts::LaunchMilestone milestone,
               contracts::LaunchError error = contracts::LaunchError::None,
               std::string detail = {});
    bool Fail(contracts::LaunchError error, std::string detail);
    void Observe();
    void ObserveStartup();
    bool SetBinding(std::string_view key, runtime::PropertyValue value);
    std::uint64_t LaunchApplication(std::string_view app_id);
    std::uint64_t SubscribeInstances();
    std::uint64_t SelectTheme(std::string_view id);
    std::uint64_t SelectColorScheme(std::string_view scheme);
    bool HandleCloseRequested();
    void AdvanceCloseDecision();
    std::uint32_t OwnerFeedbackCapabilities() const;
    contracts::FeedbackAdmission
    SubmitOwnerFeedback(const contracts::OwnerFeedbackRequest &request);
    bool DismissOwnerFeedback(std::uint64_t request_id);
    void AdvanceOwnerFeedback();
    void HandleControlValue(const runtime::ControlEdit &edit);
    void HandleTextEdit(std::string_view action, std::string_view text);
    void HandleAction(std::string_view action);
    void HandleHoverAction(std::string_view action);
    bool TogglePopup(std::string_view popup_for);
    std::string ExportParentWindow() const;
    void HandleGesture(const contracts::GestureEvent &event);
    bool ApplySandbox(const launch::AppPackage &pkg, launch::SandboxProfile granted_profile);
    void PrepareBusiness();
    bool StartSharedPanel(SharedPanel);
    void TakeSharedPanels();
    bool InstallSharedPanels();
    void StopSharedPanels();
    bool StartBusiness();
    void DispatchBusinessWork();
    std::uint32_t OwnerTaskCapabilities() const;
    bool RequestOwnerTask(const contracts::OwnerTaskRequest &request);
    bool CancelOwnerTaskRequest(std::uint64_t request_id);
    bool HandleOwnerTaskAction(std::string_view action);
    void AdvanceOwnerTask();
    bool OwnerTaskNeedsWork() const;
    void RetireOwnerTaskController();
    std::optional<runtime::TaskIdentity> BeginFileTask(const contracts::OwnerTaskRequest &);
    void AdvanceFileTask();
    bool HandleFileTaskAction(std::string_view);
    bool HandleFileTaskText(std::string_view, std::string_view);
    runtime::OwnerFilePanelView FilePanelView() const;
    bool PublishFilePanel();
    void NavigateFileTask(std::string directory);
    void ValidateFileSelection(bool overwrite);
    std::string FileHomeDirectory() const;
    bool StartMasterPreparation();
    bool MasterPreparationFailed(contracts::LaunchError, std::string);
    void UiSubmitted(runtime::UiLoadId load);
    void TakeMasterCompletion();
    void TakePreviewCompletion();
    bool InstallPreview();
    bool InstallMaster();
    void TakeRegionCompletions();
    bool InstallRegions();
    bool RegionsNeedWork() const;
    void RejectRegion(std::string_view, runtime::LoadDiagnostic);
    void RejectDependentRegions();
    void DrainLaunches();
    AppHost *owner{};
};
} // namespace prism::sdk
