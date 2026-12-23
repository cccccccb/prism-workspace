#pragma once
#include "prism/contracts/launch.hpp"
#include "prism/contracts/theme.hpp"
#include "prism/launch/package.hpp"
#include "prism/runtime/load_session.hpp"
#include "prism/runtime/session_task_budget.hpp"
#include "prism/runtime/ui_install.hpp"
#include "prism/runtime/ui_load.hpp"
#include "prism/sdk/module_session.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <poll.h>
#include <span>
#include <string>

namespace prism::sdk {
struct HostConfig {
    std::string socket;
    std::string font_path{}; // Empty auto-resolves via OS font catalog (Fontconfig).
    contracts::RequestId request{1};
    contracts::InstanceId instance{1};
    std::function<void(const contracts::LaunchEvent &)> on_event;
    std::function<std::uint64_t(std::string_view)> launch_app;
    std::function<std::uint64_t()> subscribe_instances;
    std::function<std::uint64_t(std::string_view)> select_theme;
    std::function<std::uint64_t(std::string_view)> select_color_scheme;
    ModuleSession::LayoutSubscribeSink subscribe_layout;
    ModuleSession::ControlSink submit_layout_control;
    ModuleSession::WorkspaceCommandSink submit_workspace_command;
    std::optional<std::size_t> gpu_resource_cache_bytes;
    std::optional<contracts::ThemeSnapshot> initial_theme;
    std::shared_ptr<runtime::SessionTaskBudget> task_budget;
    std::filesystem::path system_ui_root; // Trusted system resource override; empty uses prefix.
    std::size_t task_workers{2};          // Same pipeline; 1 provides serial preparation.
    runtime::UiInstallLimits install_limits{};
    ModuleSessionLimits module_limits{};
    bool enforce_sandbox{true};
};

// Local observations only; these are not worker/public launch milestones.
struct HostUiState {
    runtime::UiLoadId preview_load;
    runtime::UiLoadId master_load;
    bool preview_submitted{}, preview_presented{};
    bool master_prepared{}, master_installed{}, master_submitted{}, master_presented{};
    bool failed{}, cancelled{};
    std::size_t component_count{}, critical_prepared{}, deferred_prepared{};
    std::size_t deferred_diagnostics{};
    std::size_t deferred_installed{}, deferred_rejected{};
    runtime::UiInstallStats install_stats{};
    bool business_work_pending{}, business_work_completion_ready{};
    bool deferred_started{};
    bool master_images_ready{};
    std::size_t master_image_count{};
    std::uint64_t read_us{}, prepare_us{};
    std::uint64_t master_first_submission{}, master_presented_submission{};
    std::uint64_t submission_count{}, presentation_count{}, last_presented_submission{};
    std::optional<runtime::LoadDiagnostic> master_diagnostic;
};

// Monotonic owner observations, not raw GPU or worker event timestamps.
// Processing time excludes this owner's measured poll calls; it still includes
// descheduling outside poll. CPU samples use CLOCK_THREAD_CPUTIME_ID; compare
// pump_cpu_sample_count with pump_processing_count before using their total.
struct HostStartupStats {
    std::uint64_t bind_ns{}, master_queued_ns{};
    std::uint64_t preview_installed_ns{}, preview_submitted_ns{}, preview_presented_ns{};
    std::uint64_t master_prepared_ns{}, master_installed_ns{};
    std::uint64_t master_submitted_ns{}, master_presented_ns{};
    std::uint64_t backend_ready_ns{}, deferred_complete_ns{};
    std::uint64_t frontend_prepare_us{}, preview_prepare_us{};
    std::uint64_t driver_prepare_us{};
    bool driver_preparation_attempted{}, driver_preparation_ready{};
    std::uint64_t module_load_us{}, module_create_us{};
    std::uint64_t egl_init_us{}, ganesh_init_us{}, first_submit_build_us{};
    std::uint64_t first_render_us{}, first_swap_us{};
    std::uint64_t pump_processing_last_us{}, pump_processing_count{};
    std::uint64_t pump_processing_total_us{}, pump_processing_max_us{};
    std::uint64_t pump_wall_last_ns{}, pump_wall_total_ns{};
    std::uint64_t pump_wait_last_ns{}, pump_wait_total_ns{};
    std::uint64_t pump_cpu_last_ns{}, pump_cpu_total_ns{}, pump_cpu_sample_count{};
    std::uint64_t pump_poll_count{}, pump_zero_timeout_polls{};
};

// PrepareFrontend and optional PrepareDriver run in the final worker process.
// Bind queues frontend preparation; the Host owner commits Scene candidates.
// Wayland, surfaces and GPU objects remain on the frontend's render owner.
class AppHost {
public:
    explicit AppHost(HostConfig config);
    ~AppHost();
    AppHost(const AppHost &) = delete;
    AppHost &operator=(const AppHost &) = delete;
    bool PrepareFrontend();
    // Optional, once per idle Host after PrepareFrontend in the final process.
    // This prepares driver libraries without Wayland/GPU objects. False leaves
    // Bind's ordinary cold initialization available; bound/closed Hosts reject it.
    bool PrepareDriver();
    bool Assign(contracts::RequestId request, contracts::InstanceId instance);
    void DeliverLaunchEvent(const contracts::LaunchEvent &event);
    void DeliverInstanceEvent(const contracts::InstanceUpdate &event);
    void DeliverThemeEvent(const contracts::ThemeEvent &event);
    void DeliverLayoutState(const contracts::LayoutStateEvent &event);
    void DeliverLayoutControlResult(const contracts::LayoutControlResult &event);
    bool ApplyTheme(const contracts::ThemeSnapshot &, std::string *diagnostic = nullptr);
    std::uint64_t ThemeGeneration() const;
    // Deferred presentation still requires Master submission and backend readiness.
    // It never emits FirstPresented until actual presentation feedback arrives.
    bool Bind(const launch::AppPackage &package, bool deferred_presentation = false,
              launch::SandboxProfile granted_sandbox = launch::SandboxProfile::App);
    // Negative timeout waits for events/deadlines. Descriptors are borrowed;
    // readiness is returned to the caller after Wayland's read lock is released.
    bool Pump(int timeout_ms, std::span<pollfd> wake_fds = {});
    HostUiState GetUiState() const;
    HostStartupStats GetStartupStats() const;
    bool IsCloseRequested() const;
    void Close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace prism::sdk
