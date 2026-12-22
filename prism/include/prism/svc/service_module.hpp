#pragma once

#include "prism/protocols/common.hpp"
#include "prism/svc/protocol.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::svc {

using ClientId = std::uint64_t;

class ServiceResponder {
public:
    virtual ~ServiceResponder() = default;

    virtual void Reply(ClientId client_id, std::uint64_t req_id, ServiceId service_id,
                       std::uint32_t method_id, Status status, std::vector<std::uint8_t> payload,
                       std::uint8_t flags = static_cast<std::uint8_t>(FrameFlags::JsonDto),
                       int attached_fd = -1) = 0;

    virtual void EmitEvent(ClientId client_id, std::uint64_t sub_id, ServiceId service_id,
                           std::uint32_t topic_id, std::vector<std::uint8_t> payload,
                           std::uint8_t flags = static_cast<std::uint8_t>(FrameFlags::JsonDto),
                           int attached_fd = -1) = 0;

    virtual WorkerPool &Workers() noexcept = 0;
};

struct ServiceCallContext {
    ClientId client_id{0};
    std::uint64_t req_id{0};
    ServiceId service_id{kInvalidServiceId};
    std::uint32_t method_id{0};
    std::uint8_t flags{0};
    const PeerIdentity *peer{nullptr};
    std::span<const std::uint8_t> payload;
    int attached_fd{-1};
    ServiceResponder *responder{nullptr};

    void ReplyOk(std::vector<std::uint8_t> body, int fd = -1) const
    {
        if (responder) {
            responder->Reply(client_id, req_id, service_id, method_id, Status::Ok, std::move(body),
                             static_cast<std::uint8_t>(FrameFlags::JsonDto), fd);
        }
    }

    template <typename Dto> void ReplyDto(const Dto &dto, int fd = -1) const
    {
        ReplyOk(proto::EncodeDto(dto), fd);
    }

    void ReplyError(Status status, std::string_view message) const
    {
        if (responder) {
            const proto::ErrorDetail detail{std::string(message)};
            responder->Reply(client_id, req_id, service_id, method_id, status,
                             proto::EncodeDto(detail),
                             static_cast<std::uint8_t>(FrameFlags::JsonDto), -1);
        }
    }
};

struct ServiceSubscribeContext {
    ClientId client_id{0};
    std::uint64_t sub_id{0};
    ServiceId service_id{kInvalidServiceId};
    std::uint32_t topic_id{0};
    const PeerIdentity *peer{nullptr};
    std::span<const std::uint8_t> filter_payload;
    ServiceResponder *responder{nullptr};
    bool *defer_reply{nullptr};
};

class IServiceModule {
public:
    virtual ~IServiceModule() = default;

    virtual ServiceDescriptor Descriptor() const noexcept = 0;
    virtual void HandleCall(const ServiceCallContext &ctx) = 0;

    virtual Status HandleSubscribe(const ServiceSubscribeContext &)
    {
        return Status::NotFound;
    }

    virtual void HandleUnsubscribe(ClientId, std::uint64_t)
    {
    }

    virtual void HandleCancel(ClientId, std::uint64_t)
    {
    }

    virtual void OnClientDisconnected(ClientId)
    {
    }
};

class StubServiceModule final : public IServiceModule {
public:
    StubServiceModule(ServiceDescriptor descriptor, std::string unavailable_reason)
        : descriptor_(descriptor), reason_(std::move(unavailable_reason))
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return descriptor_;
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        ctx.ReplyError(Status::Unavailable, reason_);
    }

    Status HandleSubscribe(const ServiceSubscribeContext &) override
    {
        return Status::Unavailable;
    }

private:
    ServiceDescriptor descriptor_;
    std::string reason_;
};

class BrokerPolicyEngine;
class SessionGrantStore;

std::unique_ptr<IServiceModule> CreateSettingsService(const std::filesystem::path &db_path);
std::unique_ptr<IServiceModule>
CreateFsService(const std::filesystem::path &sandbox_root,
                std::shared_ptr<SessionGrantStore> grants = nullptr);
std::unique_ptr<IServiceModule> CreateFileChooserService(std::shared_ptr<SessionGrantStore> grants,
                                                         BrokerPolicyEngine &policy);
std::unique_ptr<IServiceModule> CreateDialogService(BrokerPolicyEngine &policy);
std::unique_ptr<IServiceModule> CreateNotifyService(BrokerPolicyEngine &policy);
std::unique_ptr<IServiceModule> CreateSystemService();
std::unique_ptr<IServiceModule> CreateFontsService();
std::unique_ptr<IServiceModule> CreateAppsService(std::vector<std::filesystem::path> app_roots);
std::unique_ptr<IServiceModule> CreateNetStubService();
std::unique_ptr<IServiceModule> CreateAudioStubService();
std::unique_ptr<IServiceModule> CreateMediaStubService();

} // namespace prism::svc
