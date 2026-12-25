#include "wlr_server_internal.hpp"

namespace prism::wm {
WlrServer::Registration::~Registration()
{
    if (pidfd >= 0) {
        close(pidfd);
    }
}

void WlrServer::AttachControl(int fd, int parent_pid)
{
    launch::VerifyControlPeer(fd, parent_pid);
    control_ = std::make_unique<launch::Stream>(fd, launch::ControlFrameSize);
    launch::ControlMessage ready;
    ready.permit.session = control_session_;
    ready.permit.pid = getpid();
    ready.success = true;
    control_->Queue(launch::EncodeControl(ready));
    control_->Flush();
}

void WlrServer::NotifyView(WlrXdgView *view, launch::ControlType type)
{
    if (!control_ || !view->instance) {
        return;
    }
    launch::ControlMessage message;
    message.type = type;
    message.permit.session = control_session_;
    message.permit.instance = {view->instance};
    message.permit.pid = view->pid;
    message.permit.wm_capabilities = view->wm_capabilities;
    message.success = true;
    if (!control_->Queue(launch::EncodeControl(message))) {
        control_failed_ = true;
    } else {
        control_->Flush();
    }
}

void WlrServer::PumpControl()
{
    if (!control_) {
        return;
    }
    try {
        for (const auto &frame : control_->Receive()) {
            auto m = launch::DecodeControl(frame);
            const auto &p = m.permit;
            if (p.session != control_session_) {
                throw std::runtime_error("Wrong WM session");
            }
            if (m.type == launch::ControlType::LayoutControl) {
                HandleLayoutControl(m);
            } else if (m.type == launch::ControlType::WorkspaceCommand) {
                HandleWorkspaceCommand(m);
            } else if (m.type == launch::ControlType::ApplyPresetTopology) {
                if (compositor_ &&
                    compositor_->GetTreeEngine().ApplyDeclarativeTopology(m.preset_topology)) {
                    if (overview_active_ || overview_exiting_) {
                        overview_active_ = false;
                        overview_exiting_ = false;
                        overview_stage_bounds_ = {};
                        ClearOverviewGeometries();
                    }
                    ArrangeXdgViews();
                    SynchronizeXdgFocus();
                    PRISM_LOG_INFO("WLR-CONTROL",
                                   "Applied declarative preset topology '%s' on workspace '%s' "
                                   "(%zu nodes)",
                                   m.preset_topology.preset_id.c_str(),
                                   m.preset_topology.workspace_name.c_str(),
                                   m.preset_topology.nodes.size());
                }
            } else if (m.type == launch::ControlType::LayoutSubscribe) {
                layout_subscribed_ = m.layout_subscribe;
                layout_sent_revision_ = 0;
            } else if (m.type == launch::ControlType::InstallTheme) {
                m.type = launch::ControlType::ThemeApplied;
                m.theme_applied = InstallTheme(m.theme);
                m.theme = {};
                m.success = m.theme_applied.success;
                if (!control_->Queue(launch::EncodeControl(m))) {
                    control_failed_ = true;
                }
            } else if (m.type == launch::ControlType::Grant) {
                if (const auto existing = registrations_.find(p.pid);
                    existing != registrations_.end()) {
                    pollfd dead{existing->second->pidfd, POLLIN, 0};
                    if (existing->second->pidfd < 0 || poll(&dead, 1, 0) != 0) {
                        layout_controls_.Revoke(existing->second->permit.instance);
                        registrations_.erase(existing);
                    }
                }
                bool occupied = !contracts::ValidWmCapabilities(p.wm_capabilities);
                for (const auto &[pid, r] : registrations_) {
                    if (r->permit.instance == p.instance) {
                        occupied = true;
                    }
                }
                m.type = launch::ControlType::Registered;
                m.success = false;
                if (p.pid && p.request.value && p.instance.value && !occupied &&
                    !registrations_.contains(p.pid) && p.expires_ns > launch::MonotonicNs()) {
                    auto r = std::make_unique<Registration>();
                    r->permit = p;
                    r->pidfd = syscall(SYS_pidfd_open, p.pid, 0);
                    pollfd dead{r->pidfd, POLLIN, 0};
                    if (r->pidfd >= 0 && poll(&dead, 1, 0) == 0) {
                        registrations_.emplace(p.pid, std::move(r));
                        m.success = true;
                    }
                }
                control_->Queue(launch::EncodeControl(m));
            } else if (m.type == launch::ControlType::Revoke) {
                std::string revoked_ws = p.target_workspace;
                std::uint32_t revoked_slot = p.target_slot_id;
                auto r = registrations_.find(p.pid);
                if (r != registrations_.end() && r->second->permit.instance == p.instance) {
                    if (revoked_slot == 0U) {
                        revoked_slot = r->second->permit.target_slot_id;
                        revoked_ws = r->second->permit.target_workspace;
                    }
                    const bool had_layout_control = r->second->permit.HasWmCapability(
                        contracts::WmCapabilityFlags::LayoutControl);
                    layout_controls_.Revoke(p.instance);
                    registrations_.erase(r);
                    if (had_layout_control) {
                        RestoreDesktopGroup(true);
                    }
                }
                wl_client *client = nullptr;
                for (const auto &view : xdg_views_) {
                    if (view->instance == p.instance.value &&
                        view->pid == static_cast<pid_t>(p.pid)) {
                        client = wl_resource_get_client(view->toplevel->base->surface->resource);
                        break;
                    }
                }
                if (!client) {
                    for (const auto &layer : layer_surfaces_) {
                        if (layer && layer->instance == p.instance.value &&
                            layer->pid == static_cast<pid_t>(p.pid) && layer->layer_surface) {
                            client = wl_resource_get_client(layer->layer_surface->resource);
                            break;
                        }
                    }
                }
                if (client) {
                    wl_client_destroy(client);
                }
                if (compositor_ && revoked_slot != 0U &&
                    compositor_->GetTreeEngine().ReleasePlaceholder(revoked_ws, revoked_slot)) {
                    ArrangeXdgViews();
                    SynchronizeXdgFocus();
                }
                launch::ControlMessage ack;
                ack.type = launch::ControlType::Revoked;
                ack.permit = p;
                ack.success = true;
                if (!control_->Queue(launch::EncodeControl(ack))) {
                    control_failed_ = true;
                }
            } else if (m.type == launch::ControlType::Activate) {
                m.type = launch::ControlType::Activated;
                m.success = false;
                bool target_alive = false;
                if (const auto reg = registrations_.find(static_cast<pid_t>(p.pid));
                    reg != registrations_.end() && reg->second->permit.instance == p.instance &&
                    reg->second->pidfd >= 0) {
                    pollfd dead{reg->second->pidfd, POLLIN, 0};
                    target_alive = (poll(&dead, 1, 0) == 0);
                }
                if (target_alive) {
                    for (const auto &view : xdg_views_) {
                        if (view->instance == p.instance.value &&
                            view->pid == static_cast<pid_t>(p.pid) && view->mapped &&
                            !view->dialog) {
                            FocusXdgView(view.get());
                            m.success = true;
                            break;
                        }
                    }
                }
                control_->Queue(launch::EncodeControl(m));
            } else {
                throw std::runtime_error("Unexpected launcher control message");
            }
        }
        control_->Flush();
        if (control_->Closed()) {
            control_failed_ = true;
        }
    } catch (const std::exception &error) {
        PRISM_LOG_ERROR("WLR-CONTROL", "%s", error.what());
        control_failed_ = true;
        control_->Close();
    }
    if (control_failed_) {
        layout_controls_.Reset();
    }
}

contracts::ThemeApplied WlrServer::InstallTheme(const contracts::ThemeSnapshot &snapshot)
{
    contracts::ThemeApplied applied{snapshot.generation, false, {}};
    std::shared_ptr<const contracts::ThemeSnapshot> next;
    try {
        if (!snapshot.generation) {
            throw std::invalid_argument("Theme generation must be nonzero");
        }
        // Also enforce the serialized payload bound on direct trusted callers.
        contracts::EncodeTheme(snapshot);
        if (snapshot.schema_version >= 3 &&
            !contracts::FindMotion(snapshot.motion, "panel.visibility")) {
            throw std::invalid_argument("Theme motion lacks panel.visibility");
        }
        if (theme_snapshot_ && snapshot.generation <= theme_snapshot_->generation) {
            if (snapshot == *theme_snapshot_) {
                return {snapshot.generation, true, "Already installed"};
            }
            throw std::invalid_argument("Theme generation must increase");
        }
        next = std::make_shared<const contracts::ThemeSnapshot>(snapshot);
    } catch (const std::exception &error) {
        applied.detail = error.what();
        return applied;
    }
    group_geometry_.reset();
    ClearSurfaceGeometries();

    theme_ = ThemeGeometry::FromTheme(*next);
    const auto deco_spec = decoration::TilingDecorationSpec::FromTheme(*next);
    if (compositor_) {
        compositor_->SetDecorationSpec(deco_spec);
    }
    if (drag_manager_) {
        drag_manager_->SetSpec(deco_spec);
    }
    theme_snapshot_ = std::move(next);
    recovery_visible_ = false;
    ArrangeXdgViews();
    applied.success = true;
    applied.detail = "Installed";
    return applied;
}

} // namespace prism::wm
