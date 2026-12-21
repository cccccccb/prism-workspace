#pragma once

#include "prism/contracts/app_module.h"
#include "prism/svc/contracts.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>

namespace prism::app {

class StateBatchGuard {
public:
    explicit StateBatchGuard(const PrismHostApiV1 *host) noexcept;
    ~StateBatchGuard() noexcept;

    StateBatchGuard(const StateBatchGuard &) = delete;
    StateBatchGuard &operator=(const StateBatchGuard &) = delete;

private:
    const PrismHostApiV1 *host_{nullptr};
    bool active_{false};
};

template <typename T> struct ServiceResult {
    svc::Status status{svc::Status::Ok};
    T value{};
    std::string diagnostic;
    int attached_fd{-1};

    bool Ok() const noexcept
    {
        return status == svc::Status::Ok;
    }
};

class ServiceClient;

class CallGuard {
public:
    CallGuard() noexcept = default;
    CallGuard(ServiceClient *client, std::uint64_t req_id) noexcept;
    ~CallGuard() noexcept;

    CallGuard(const CallGuard &) = delete;
    CallGuard &operator=(const CallGuard &) = delete;

    CallGuard(CallGuard &&other) noexcept;
    CallGuard &operator=(CallGuard &&other) noexcept;

    std::uint64_t Id() const noexcept
    {
        return req_id_;
    }

    explicit operator bool() const noexcept
    {
        return req_id_ != 0;
    }

    void Release() noexcept
    {
        client_ = nullptr;
        req_id_ = 0;
    }

    void Cancel() noexcept;

private:
    ServiceClient *client_{nullptr};
    std::uint64_t req_id_{0};
};

class ScopedSubscription {
public:
    ScopedSubscription() noexcept = default;
    ScopedSubscription(ServiceClient *client, std::uint64_t sub_id) noexcept;
    ~ScopedSubscription() noexcept;

    ScopedSubscription(const ScopedSubscription &) = delete;
    ScopedSubscription &operator=(const ScopedSubscription &) = delete;

    ScopedSubscription(ScopedSubscription &&other) noexcept;
    ScopedSubscription &operator=(ScopedSubscription &&other) noexcept;

    std::uint64_t Id() const noexcept
    {
        return sub_id_;
    }

    explicit operator bool() const noexcept
    {
        return sub_id_ != 0;
    }

    void Unsubscribe() noexcept;

private:
    ServiceClient *client_{nullptr};
    std::uint64_t sub_id_{0};
};

template <typename ReplyDto> struct TypedReplyDispatcher {
    std::function<void(ServiceResult<ReplyDto>)> callback;

    void operator()(const PrismServiceReplyV1 &reply) const
    {
        if (!callback) {
            return;
        }

        ServiceResult<ReplyDto> out;
        out.status = static_cast<svc::Status>(reply.status_code);
        out.attached_fd = reply.attached_fd;
        if (reply.diagnostic.data && reply.diagnostic.size > 0) {
            out.diagnostic.assign(reply.diagnostic.data, reply.diagnostic.size);
        }

        const std::span<const std::uint8_t> bytes(reply.payload.data, reply.payload.size);
        if (out.status != svc::Status::Ok) {
            svc::ErrorDetailDto err;
            if (out.diagnostic.empty() && svc::DecodeDto(bytes, err)) {
                out.diagnostic = std::move(err.message);
            }
            callback(std::move(out));
            return;
        }

        if (!svc::DecodeDto(bytes, out.value)) {
            out.status = svc::Status::InternalError;
            out.diagnostic = "Failed to decode service reply DTO";
        }

        callback(std::move(out));
    }
};

template <typename EventDto> struct TypedEventDispatcher {
    std::function<void(const EventDto &, int)> callback;

    void operator()(const PrismServiceEventV1 &event) const
    {
        if (!callback) {
            return;
        }

        EventDto dto;
        const std::span<const std::uint8_t> bytes(event.payload.data, event.payload.size);
        if (svc::DecodeDto(bytes, dto)) {
            callback(dto, event.attached_fd);
        }
    }
};

class ServiceClient {
public:
    using RawReplyHandler = std::function<void(const PrismServiceReplyV1 &)>;
    using RawEventHandler = std::function<void(const PrismServiceEventV1 &)>;

    explicit ServiceClient(const PrismHostApiV1 *host) noexcept;
    ~ServiceClient() noexcept;

    ServiceClient(const ServiceClient &) = delete;
    ServiceClient &operator=(const ServiceClient &) = delete;

    bool Available() const noexcept;

    std::uint64_t InvokeRaw(svc::ServiceId service, std::uint32_t method_id,
                            std::span<const std::uint8_t> payload, RawReplyHandler on_reply,
                            int attached_fd = -1);
    void CancelCall(std::uint64_t req_id) noexcept;

    std::uint64_t SubscribeRaw(svc::ServiceId service, std::uint32_t topic_id,
                               std::span<const std::uint8_t> filter_payload,
                               RawEventHandler on_event);
    void Unsubscribe(std::uint64_t sub_id) noexcept;
    void CancelAll() noexcept;

    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);

    template <typename ReqDto, typename ReplyDto>
    CallGuard Call(svc::ServiceId service, std::uint32_t method_id, const ReqDto &req,
                   std::function<void(ServiceResult<ReplyDto>)> on_reply, int attached_fd = -1)
    {
        const auto bytes = svc::EncodeDto(req);
        const std::uint64_t id =
            InvokeRaw(service, method_id, bytes,
                      TypedReplyDispatcher<ReplyDto>{std::move(on_reply)}, attached_fd);
        return CallGuard(this, id);
    }

    template <typename ReplyDto>
    CallGuard CallEmpty(svc::ServiceId service, std::uint32_t method_id,
                        std::function<void(ServiceResult<ReplyDto>)> on_reply)
    {
        const std::uint64_t id = InvokeRaw(service, method_id, {},
                                           TypedReplyDispatcher<ReplyDto>{std::move(on_reply)}, -1);
        return CallGuard(this, id);
    }

    template <typename FilterDto, typename EventDto>
    ScopedSubscription Subscribe(svc::ServiceId service, std::uint32_t topic_id,
                                 const FilterDto &filter,
                                 std::function<void(const EventDto &, int)> on_event)
    {
        const auto bytes = svc::EncodeDto(filter);
        const std::uint64_t id = SubscribeRaw(service, topic_id, bytes,
                                              TypedEventDispatcher<EventDto>{std::move(on_event)});
        return ScopedSubscription(this, id);
    }

private:
    const PrismHostApiV1 *host_{nullptr};
    std::unordered_map<std::uint64_t, RawReplyHandler> pending_calls_;
    std::unordered_map<std::uint64_t, RawEventHandler> subscriptions_;
};

class BrokerClient {
public:
    explicit BrokerClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard ListServices(std::function<void(ServiceResult<svc::BrokerListServicesReplyDto>)> cb);
    CallGuard Describe(svc::ServiceId service,
                       std::function<void(ServiceResult<svc::BrokerDescribeReplyDto>)> cb);
    CallGuard GetAuditLog(std::function<void(ServiceResult<svc::BrokerAuditLogReplyDto>)> cb);

private:
    ServiceClient &client_;
};

class SettingsClient {
public:
    explicit SettingsClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard Get(std::string key, std::function<void(ServiceResult<svc::SettingsGetReplyDto>)> cb);
    CallGuard Set(std::string key, std::string value_json,
                  std::function<void(ServiceResult<svc::SettingsGetReplyDto>)> cb);
    CallGuard Remove(std::string key,
                     std::function<void(ServiceResult<svc::SettingsGetReplyDto>)> cb);
    CallGuard ListPrefix(std::string prefix, std::uint32_t limit,
                         std::function<void(ServiceResult<svc::SettingsListReplyDto>)> cb);
    ScopedSubscription
    SubscribeChanged(std::string prefix,
                     std::function<void(const svc::SettingsChangedEventDto &, int)> cb);

private:
    ServiceClient &client_;
};

class FsClient {
public:
    explicit FsClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard ReadText(std::string path,
                       std::function<void(ServiceResult<svc::FsReadTextReplyDto>)> cb);
    CallGuard WriteAtomic(std::string path, std::string content,
                          std::function<void(ServiceResult<svc::FsWriteAtomicReplyDto>)> cb,
                          bool create_parents = true);
    CallGuard Stat(std::string path, std::function<void(ServiceResult<svc::FsStatReplyDto>)> cb);
    CallGuard ListDir(std::string path,
                      std::function<void(ServiceResult<svc::FsListDirReplyDto>)> cb);
    CallGuard OpenFd(std::string path, bool writable,
                     std::function<void(ServiceResult<svc::FsOpenFdReplyDto>)> cb);
    CallGuard ReadGrantedText(std::string grant_id,
                              std::function<void(ServiceResult<svc::FsReadTextReplyDto>)> cb,
                              std::string sub_path = {});
    CallGuard WriteGrantedAtomic(std::string grant_id, std::string content,
                                 std::function<void(ServiceResult<svc::FsWriteAtomicReplyDto>)> cb,
                                 std::string sub_path = {}, bool create_parents = false);
    CallGuard OpenGrantedFd(std::string grant_id, bool writable,
                            std::function<void(ServiceResult<svc::FsOpenFdReplyDto>)> cb,
                            std::string sub_path = {});
    CallGuard ListGrantedDir(std::string grant_id,
                             std::function<void(ServiceResult<svc::FsListDirReplyDto>)> cb,
                             std::string sub_path = {});

private:
    ServiceClient &client_;
};

class FileChooserClient {
public:
    explicit FileChooserClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard Open(const PrismHostApiV1 *host, svc::FileChooserOpenRequestDto req,
                   std::function<void(ServiceResult<svc::FileChooserOpenReplyDto>)> cb);
    CallGuard Open(svc::FileChooserOpenRequestDto req,
                   std::function<void(ServiceResult<svc::FileChooserOpenReplyDto>)> cb);
    CallGuard Cancel(std::uint64_t request_id,
                     std::function<void(ServiceResult<svc::FileChooserCancelReplyDto>)> cb);

private:
    ServiceClient &client_;
};

class SystemClient {
public:
    explicit SystemClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard GetInfo(std::function<void(ServiceResult<svc::SystemInfoReplyDto>)> cb);
    CallGuard GetTelemetry(std::function<void(ServiceResult<svc::SystemTelemetryReplyDto>)> cb);
    CallGuard GetClock(std::function<void(ServiceResult<svc::SystemClockReplyDto>)> cb);

private:
    ServiceClient &client_;
};

class AppsClient {
public:
    explicit AppsClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard ListInstalled(std::function<void(ServiceResult<svc::AppsListInstalledReplyDto>)> cb);
    CallGuard Launch(std::string app_id,
                     std::function<void(ServiceResult<svc::AppsLaunchReplyDto>)> cb);

private:
    ServiceClient &client_;
};

// Stage 2.5 frozen typed facades (wire contracts already live in prismd Broker).
class NetClient {
public:
    explicit NetClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard HttpRequest(const svc::NetHttpRequestDto &req,
                          std::function<void(ServiceResult<svc::NetHttpReplyDto>)> cb);
    CallGuard GetNetworkState(std::function<void(ServiceResult<svc::NetStateReplyDto>)> cb);

private:
    ServiceClient &client_;
};

class AudioClient {
public:
    explicit AudioClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard GetState(std::function<void(ServiceResult<svc::AudioStateDto>)> cb);
    CallGuard SetVolume(double volume, std::function<void(ServiceResult<svc::AudioStateDto>)> cb);

private:
    ServiceClient &client_;
};

class MediaClient {
public:
    explicit MediaClient(ServiceClient &client) noexcept : client_(client)
    {
    }

    CallGuard Open(const svc::MediaOpenRequestDto &req,
                   std::function<void(ServiceResult<svc::MediaPlaybackStateDto>)> cb,
                   int attached_fd = -1);

private:
    ServiceClient &client_;
};

} // namespace prism::app
