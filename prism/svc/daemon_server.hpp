#pragma once

#include "broker_service.hpp"
#include "peer_authority.hpp"
#include "remote_proxy_module.hpp"
#include "session_grants.hpp"

#include "prism/svc/service_module.hpp"
#include "prism/svc/transport.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <vector>

namespace prism::svc {

struct DaemonConfig {
    std::filesystem::path socket_path;
    std::filesystem::path data_dir;
    std::vector<std::filesystem::path> app_roots;
    std::size_t worker_threads{2};
    bool strict_authority_mode{false};
    std::vector<std::filesystem::path> trusted_authority_binaries;
    std::vector<std::filesystem::path> trusted_dev_binaries;
    std::vector<std::filesystem::path> trusted_portal_binaries;
    std::vector<std::filesystem::path> trusted_shell_plugin_binaries;
    std::vector<std::filesystem::path> trusted_compositor_binaries;
};

class PrismDaemon final : public ServiceResponder, public ProviderTransport {
public:
    explicit PrismDaemon(DaemonConfig config);
    ~PrismDaemon() override;

    PrismDaemon(const PrismDaemon &) = delete;
    PrismDaemon &operator=(const PrismDaemon &) = delete;

    void RegisterModule(std::unique_ptr<IServiceModule> module);
    void RegisterCoreModules();

    bool Start();
    void Run();
    void Stop() noexcept;

    const std::filesystem::path &SocketPath() const noexcept
    {
        return config_.socket_path;
    }

    // ServiceResponder overrides (always invoked on epoll owner thread).
    void Reply(ClientId client_id, std::uint64_t req_id, ServiceId service_id,
               std::uint32_t method_id, Status status, std::vector<std::uint8_t> payload,
               std::uint8_t flags, int attached_fd) override;

    void EmitEvent(ClientId client_id, std::uint64_t sub_id, ServiceId service_id,
                   std::uint32_t topic_id, std::vector<std::uint8_t> payload, std::uint8_t flags,
                   int attached_fd) override;

    WorkerPool &Workers() noexcept override
    {
        return workers_;
    }

    // ProviderTransport overrides (always invoked on epoll owner thread).
    bool SendFrameToClient(ClientId client_id, const Frame &frame) override;
    void RemoveCallerSubscription(ClientId caller_id, std::uint64_t caller_sub_id) override;

private:
    struct ClientSession {
        ClientId id{0};
        std::unique_ptr<UdsConnection> conn;
        PeerIdentity peer;
        std::uint64_t proc_start_ticks{0};
        PeerTrustTier trust_tier{PeerTrustTier::Unregistered};
        bool authoritative{false};
        bool context_locked{false};
        std::unordered_map<std::uint64_t, ServiceId> subscriptions;
    };

    using FrameHandler = void (PrismDaemon::*)(ClientSession &, const Frame &);

    void AcceptClients();
    void HandleClientEvent(ClientId id, std::uint32_t events);
    void UpdateClientEpoll(ClientSession &session);
    void RemoveClient(ClientId id);

    void DispatchFrame(ClientSession &session, const Frame &frame);
    void HandleCallFrame(ClientSession &session, const Frame &frame);
    void HandleReplyFrame(ClientSession &session, const Frame &frame);
    void HandleCancelFrame(ClientSession &session, const Frame &frame);
    void HandleSubscribeFrame(ClientSession &session, const Frame &frame);
    void HandleUnsubscribeFrame(ClientSession &session, const Frame &frame);
    void HandleEventFrame(ClientSession &session, const Frame &frame);

    bool ApplyClientContext(ClientId id, const proto::broker::RegisterContext &req,
                            PeerIdentity &out_peer);
    Status RegisterWorkerIdentity(ClientId id, const proto::broker::RegisterWorker &req);
    Status RevokeWorkerIdentity(ClientId id, const proto::broker::RevokeWorker &req,
                                bool &out_revoked);
    void BindAuthoritativeWorker(ClientSession &session);

    DynamicRegisterResult RegisterDynamicService(ClientId id,
                                                 const proto::broker::RegisterService &req);
    Status UnregisterDynamicService(ClientId id, ServiceId service_id, bool &out_unregistered);
    void UnregisterDynamicServicesForClient(ClientId id);
    bool ForwardToDynamicService(const ServiceCallContext &caller_ctx, ServiceId target_service,
                                 std::uint32_t target_method,
                                 std::span<const std::uint8_t> target_payload);

    struct ContextBinder {
        PrismDaemon *daemon{nullptr};

        bool operator()(ClientId id, const proto::broker::RegisterContext &req,
                        PeerIdentity &out_peer) const
        {
            return daemon->ApplyClientContext(id, req, out_peer);
        }
    };

    struct WorkerRegisterAdapter {
        PrismDaemon *daemon{nullptr};

        Status operator()(ClientId id, const proto::broker::RegisterWorker &req) const
        {
            return daemon->RegisterWorkerIdentity(id, req);
        }
    };

    struct WorkerRevokeAdapter {
        PrismDaemon *daemon{nullptr};

        Status operator()(ClientId id, const proto::broker::RevokeWorker &req,
                          bool &out_revoked) const
        {
            return daemon->RevokeWorkerIdentity(id, req, out_revoked);
        }
    };

    struct ServiceRegisterAdapter {
        PrismDaemon *daemon{nullptr};

        DynamicRegisterResult operator()(ClientId id,
                                         const proto::broker::RegisterService &req) const
        {
            return daemon->RegisterDynamicService(id, req);
        }
    };

    struct ServiceUnregisterAdapter {
        PrismDaemon *daemon{nullptr};

        Status operator()(ClientId id, ServiceId service_id, bool &out_unregistered) const
        {
            return daemon->UnregisterDynamicService(id, service_id, out_unregistered);
        }
    };

    struct DynamicForwardAdapter {
        PrismDaemon *daemon{nullptr};

        bool operator()(const ServiceCallContext &caller_ctx, ServiceId target_service,
                        std::uint32_t target_method,
                        std::span<const std::uint8_t> target_payload) const
        {
            return daemon->ForwardToDynamicService(caller_ctx, target_service, target_method,
                                                   target_payload);
        }
    };

    DaemonConfig config_;
    WorkerPool workers_;
    BrokerPolicyEngine policy_;
    WorkerIdentityRegistry worker_registry_;
    std::shared_ptr<SessionGrantStore> session_grants_;
    BrokerService *broker_service_{nullptr};
    std::unordered_map<std::uint32_t, std::unique_ptr<IServiceModule>> modules_;
    std::unordered_map<std::uint32_t, RemoteProxyModule *> dynamic_proxies_;

    ScopedFd epoll_fd_;
    ScopedFd listen_fd_;
    ScopedFd shutdown_fd_;
    std::atomic<bool> running_{false};

    ClientId next_client_id_{1};
    std::unordered_map<ClientId, std::unique_ptr<ClientSession>> clients_;
    std::unordered_map<int, ClientId> fd_to_client_;
};

} // namespace prism::svc
