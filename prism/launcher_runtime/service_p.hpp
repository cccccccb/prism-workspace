#pragma once
#include "authority_client_p.hpp"
#include "prism/contracts/theme.hpp"
#include "prism/launch/control_protocol.hpp"
#include "prism/launch/error.hpp"
#include "prism/launch/instance_state.hpp"
#include "prism/launch/package.hpp"
#include "prism/launch/stream.hpp"
#include "prism/launch/worker_protocol.hpp"
#include "prism/launcher/service.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <sys/types.h>
#include <utility>
#include <vector>

namespace prism::launcher::detail {
using namespace contracts;
std::uint64_t Now();
void Require(bool valid, const char *detail);

struct Owner {
    bool worker{};
    std::uint64_t endpoint{}, request{};
};

struct ThemeRequestKey {
    std::string id;
    std::string color_scheme;
    std::string motion_id;
    bool operator==(const ThemeRequestKey &) const = default;
};

struct Endpoint {
    std::unique_ptr<launch::Stream> stream;
    std::map<std::uint64_t, std::uint64_t> requests;
    std::uint64_t partial_since{}, subscription{};
    std::map<std::uint64_t, contracts::ThemeEvent> theme_requests;
    std::map<std::uint64_t, ThemeRequestKey> theme_ids;
};

enum class InstancePhase : std::uint8_t { Starting, Active, Retiring, Exited };

struct PendingActivation {
    std::uint64_t job_id{};
    InstanceId target_instance{};
    std::uint32_t target_pid{};
    std::uint32_t target_wm_capabilities{};
};

struct Job {
    Job(InstanceId instance_id, LaunchRequest source, Owner endpoint)
        : request(std::move(source)), owner(endpoint), state(request.request, instance_id),
          instance(instance_id), created(Now())
    {
    }

    std::uint64_t alias{}, pending_activation_tx{};
    std::uint32_t wm_capabilities{};
    InstancePhase phase{InstancePhase::Starting};
    bool hidden{}, autostart_session{}, mapped{}, registered{}, grant_sent{}, revoke_sent{},
        wm_revoked{}, bound_sent{}, autostart_unavailable{}, fallback_used{};

    constexpr bool HasWmCapability(contracts::WmCapabilityFlags flag) const noexcept
    {
        return contracts::HasWmCapability(wm_capabilities, flag);
    }

    LaunchRequest request;
    Owner owner;
    launch::InstanceState state;
    InstanceId instance;
    std::string target_workspace;
    std::string target_preset_id;
    std::uint32_t target_slot_id{0U};
    std::vector<LaunchEvent> history;
    std::uint64_t created;
};

struct Worker : Endpoint {
    enum class Phase { Preparing, Idle, Assigned, Finishing, Stopping };
    pid_t pid{};
    Phase phase{Phase::Preparing};
    std::uint64_t job{}, created{}, finish_at{}, kill_at{}, closed_at{}, theme_generation{};
    bool frontend_ready{}, layout_revoked{};
    std::uint64_t layout_subscription{}, layout_revision{};
    std::set<std::uint64_t> layout_requests;
};
} // namespace prism::launcher::detail

namespace prism::launcher {
using namespace contracts;
using detail::Endpoint;
using detail::Job;
using detail::Owner;
using detail::Worker;

// Private state shared by the service's endpoint, transaction and worker stages.
struct Service::Impl {
    explicit Impl(ServiceConfig value);
    ServiceConfig config;
    int listener{-1}, lock{-1};
    std::filesystem::path socket_path;
    dev_t socket_device{};
    ino_t socket_inode{};
    std::map<std::uint64_t, Endpoint> clients;
    std::map<pid_t, Worker> workers;
    std::map<std::uint64_t, std::unique_ptr<Job>> jobs;
    std::map<std::uint64_t, detail::PendingActivation> pending_activations;
    std::set<std::string> private_apps;
    std::uint64_t next_endpoint{1}, next_job{1}, next_activation_tx{1}, retry_at{};
    bool shutting_down{}, control_failed{};
    int signal_fd{-1};
    std::unique_ptr<launch::Stream> control;
    std::uint64_t session{}, opened_at{};
    launch::LayoutSnapshotCache layout_snapshot;
    ThemeSnapshot theme, committed_theme;
    std::string motion_override, committed_motion_override;
    bool theme_ready{};
    std::shared_ptr<runtime::SessionTaskBudget> load_budget;
    detail::PrismdAuthorityClient authority;

    struct ThemeTransaction {
        Owner owner;
        std::uint64_t request{}, deadline{};
        ThemeSnapshot previous;
        std::string previous_motion_override;
        std::set<pid_t> pending;
        bool wm_pending{}, rollback{};
        std::string detail;
    };

    std::optional<ThemeTransaction> theme_transaction;

    ~Impl();
    void Open();
    Endpoint *Find(Owner owner);
    void Deliver(Owner owner, LaunchEvent event);
    bool Event(Job &job, LaunchMilestone milestone, LaunchError error = LaunchError::None,
               std::string detail = {}, int exit_code = 0);
    void DeliverUpdate(Owner owner, InstanceUpdate update);
    void Subscribe(Owner owner, InstanceSubscribe request);
    void WindowChanged(Job &job, bool mapped);
    void StopWorker(Worker &worker);
    void FinishWorker(Worker &worker);
    void AutostartUnavailable(Job &job);
    std::vector<std::string> FilterCapabilitiesForPackage(const launch::AppPackage &package) const;
    std::uint32_t
    ResolveWmCapabilities(const std::vector<std::string> &granted_caps) const noexcept;
    ThemeEvent ThemeResult(std::uint64_t request, ThemeStatus status,
                           std::string detail = {}) const;
    void DeliverTheme(Owner owner, const ThemeEvent &event);
    void SendWmTheme();
    void SendWorkerTheme(Worker &worker);
    void PublishThemeToHosts();
    void FinishTheme();
    void RollbackTheme(std::string detail);
    void ThemeAck(Worker &worker, const ThemeApplied &ack);
    void SelectTheme(Owner owner, const ThemeRequest &request);
    void SendControl(launch::ControlType type, const Job &job, std::uint64_t transaction = 0);
    void RevokeWm(Job &job);
    Job *FindWmJob(InstanceId instance, std::uint32_t pid) const noexcept;
    std::uint64_t FindActivatableJob(std::string_view app_id,
                                     std::uint64_t exclude_job = 0) const noexcept;
    void RetireJob(Job &job);
    void ResolveLostActivationTarget(Job &job, bool target_startup_failed, LaunchError error,
                                     std::string detail);
    void NotifyAliasesTargetLost(std::uint64_t target_job_id, bool target_startup_failed,
                                 LaunchError error, const std::string &detail);
    std::uint64_t EnqueueLaunchJob(LaunchRequest source, Owner owner,
                                   std::uint64_t activation_target, std::uint32_t wm_capabilities,
                                   bool hidden, std::string target_workspace = {},
                                   std::uint32_t target_slot_id = 0U,
                                   std::string target_preset_id = {});
    void Fail(Job &job, LaunchError error, std::string detail);
    void BootstrapAutostart();
    void ReadControl();
    void SubscribeLayout();
    Job *LayoutOwner(const Worker &worker, bool controls) const;
    void SubscribeWorkerLayout(Worker &worker, const LayoutSubscription &request);
    void PublishWorkerLayout(Worker &worker);
    void PublishLayout();
    void RequestLayoutControl(Worker &worker, const LayoutControlRequest &request);
    void RequestWorkspaceCommand(Worker &worker, const WorkspaceCommand &command);
    void ApplyWorkspacePreset(const Job &caller_job, std::string_view preset_id);
    void LaunchAppIntoSlot(std::string_view workspace_name, std::uint32_t slot_id,
                           std::string_view app_id);
    void ReceiveLayoutControl(const launch::ControlMessage &message);
    void RevokeWorkerLayout(Worker &worker);
    void DisconnectLayout();
    void Request(Owner owner, LaunchRequest source);
    bool QueueBusLaunch(std::string_view app_id, std::uint64_t &out_job_id, svc::Status &out_status,
                        std::string &out_error);
    void Cancel(Owner owner, LaunchCancel cancel);
    void Accept();
    void ReadClient(std::uint64_t id, Endpoint &endpoint);
    void ReadWorker(Worker &worker);
    void SendWorkerBind(Worker &worker, Job &job);
    bool Spawn();
    void Reap();
    void Maintain();
    void Flush();
    int WaitTimeout() const;
    void Shutdown();
    int Run(const volatile std::sig_atomic_t &stopping, int wake_fd);
};
} // namespace prism::launcher
