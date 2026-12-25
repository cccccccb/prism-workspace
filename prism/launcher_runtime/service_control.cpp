#include "service_p.hpp"
#include <iostream>
#include <stdexcept>

namespace prism::launcher {
using detail::Now;
using detail::Require;

void Service::Impl::SendControl(launch::ControlType type, const Job &job, std::uint64_t transaction)
{
    if (!control || !session) {
        return;
    }
    launch::ControlMessage message;
    message.type = type;
    auto &p = message.permit;
    p.session = session;
    p.request = {transaction ? transaction : job.request.request.value};
    p.instance = job.instance;
    p.pid = job.state.Pid();
    p.wm_capabilities = job.wm_capabilities;
    if (type == launch::ControlType::Grant || type == launch::ControlType::Revoke) {
        p.target_workspace = job.target_workspace;
        p.target_slot_id = job.target_slot_id;
    }
    if (type == launch::ControlType::Grant) {
        launch::RandomBytes(p.token);
        p.expires_ns = Now() + 5000000000ULL;
    }
    if (!control->Queue(launch::EncodeControl(message))) {
        control_failed = true;
    }
}

void Service::Impl::RevokeWm(Job &job)
{
    if (job.alias) {
        return;
    }
    RetireJob(job);
    if (!job.grant_sent || job.revoke_sent || !job.state.Pid()) {
        return;
    }
    job.revoke_sent = true;
    SendControl(launch::ControlType::Revoke, job);
}

Job *Service::Impl::FindWmJob(InstanceId instance, std::uint32_t pid) const noexcept
{
    for (const auto &[id, job] : jobs) {
        (void)id;
        if (!job->alias && job->instance == instance && job->state.Pid() == pid) {
            return job.get();
        }
    }
    return nullptr;
}

void Service::Impl::ReadControl()
{
    if (!control) {
        return;
    }
    try {
        for (const auto &frame : control->Receive()) {
            auto m = launch::DecodeControl(frame);
            const auto &p = m.permit;
            if (m.type == launch::ControlType::Ready) {
                Require(!session && m.success, "Unexpected WM ready");
                session = p.session;
                layout_snapshot.Reset(session);
                SubscribeLayout();
                SendWmTheme();
                continue;
            }
            Require(session && p.session == session, "WM session mismatch");
            if (m.type == launch::ControlType::LayoutSnapshot) {
                layout_snapshot.Accept(std::move(m.layout_snapshot));
                PublishLayout();
                continue;
            }
            if (m.type == launch::ControlType::LayoutControlResult) {
                ReceiveLayoutControl(m);
                continue;
            }
            if (m.type == launch::ControlType::ThemeApplied) {
                Require(m.theme_applied.generation <= theme.generation, "Unexpected WM theme ACK");
                if (m.theme_applied.generation != theme.generation) {
                    continue;
                }
                if (!m.theme_applied.success) {
                    RollbackTheme("WM rejected theme: " + m.theme_applied.detail);
                    continue;
                }
                if (!theme_ready) {
                    theme_ready = true;
                    if (config.autostart) {
                        BootstrapAutostart();
                    }
                }
                if (theme_transaction) {
                    theme_transaction->wm_pending = false;
                    FinishTheme();
                }
                continue;
            }
            if (m.type == launch::ControlType::Registered) {
                auto it = jobs.find(p.request.value);
                Require(it != jobs.end(), "Unknown WM transaction");
                auto &job = *it->second;
                Require(p.instance == job.instance && p.pid == job.state.Pid() &&
                            p.wm_capabilities == job.wm_capabilities,
                        "WM identity mismatch");
                if (job.state.Terminal()) {
                    continue;
                }
                if (!m.success) {
                    Fail(job, LaunchError::RuntimeFailed, "WM rejected registration");
                    continue;
                }
                Require(!job.alias && !job.registered, "Duplicate registration ACK");
                job.registered = true;
                // Binding is gated in Maintain by the current acknowledged theme.
            } else if (m.type == launch::ControlType::Activated) {
                auto act_it = pending_activations.find(p.request.value);
                Require(act_it != pending_activations.end(), "Unknown WM activation transaction");
                const auto pending = act_it->second;
                pending_activations.erase(act_it);
                Require(p.instance == pending.target_instance && p.pid == pending.target_pid &&
                            p.wm_capabilities == pending.target_wm_capabilities,
                        "WM identity mismatch");
                auto job_it = jobs.find(pending.job_id);
                if (job_it == jobs.end()) {
                    continue;
                }
                auto &job = *job_it->second;
                if (job.state.Terminal() || !job.alias ||
                    job.pending_activation_tx != p.request.value) {
                    continue;
                }
                job.pending_activation_tx = 0U;
                if (!m.success) {
                    ResolveLostActivationTarget(job, false, LaunchError::RuntimeFailed,
                                                "WM rejected activation");
                    continue;
                }
                job.instance = pending.target_instance;
                LaunchEvent assigned{job.request.request,
                                     pending.target_instance,
                                     pending.target_pid,
                                     LaunchMilestone::WorkerAssigned,
                                     LaunchError::None,
                                     0,
                                     {}};
                Require(job.state.Apply(assigned), "Activation assignment error");
                job.history.push_back(assigned);
                Deliver(job.owner, assigned);
                Event(job, LaunchMilestone::Activated);
                job.phase = detail::InstancePhase::Active;
            } else if (m.type == launch::ControlType::Revoked) {
                Job *found = FindWmJob(p.instance, p.pid);
                Require(found && found->wm_capabilities == p.wm_capabilities &&
                            found->revoke_sent && !found->wm_revoked,
                        "Unexpected WM revoke ACK");
                found->wm_revoked = true;
            } else if (m.type == launch::ControlType::Mapped ||
                       m.type == launch::ControlType::Unmapped) {
                Job *found = FindWmJob(p.instance, p.pid);
                Require(found && found->wm_capabilities == p.wm_capabilities, "Unknown WM window");
                if (m.type == launch::ControlType::Mapped && found->state.Terminal()) {
                    continue; // An in-flight map must not revive a retired instance.
                }
                WindowChanged(*found, m.type == launch::ControlType::Mapped);
            } else {
                throw std::runtime_error("Unexpected WM reply");
            }
        }
        if (control->Closed()) {
            DisconnectLayout();
            control_failed = true;
        }
    } catch (const std::exception &error) {
        DisconnectLayout();
        std::cerr << "WM control failed: " << error.what() << std::endl;
        control_failed = true;
    }
}

void Service::Impl::SubscribeLayout()
{
    launch::ControlMessage message;
    message.type = launch::ControlType::LayoutSubscribe;
    message.permit.session = session;
    message.layout_subscribe = true;
    if (!control->Queue(launch::EncodeControl(message))) {
        DisconnectLayout();
        control_failed = true;
    }
}

} // namespace prism::launcher
