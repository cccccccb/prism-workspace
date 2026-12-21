#include "prism/app/backend_sdk.hpp"

#include <array>
#include <vector>

namespace prism::app {

namespace {

static bool HasStateBatchApi(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, commit_state_batch) + sizeof(host->commit_state_batch) &&
           host->begin_state_batch && host->commit_state_batch;
}

static bool HasServiceBusApi(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, unsubscribe_service) + sizeof(host->unsubscribe_service) &&
           host->invoke_service && host->cancel_service_call && host->subscribe_service &&
           host->unsubscribe_service;
}

static std::string ExportParentHandleIfSupported(const PrismHostApiV1 *host)
{
    if (!host ||
        host->struct_size <
            offsetof(PrismHostApiV1, export_parent_window) + sizeof(host->export_parent_window) ||
        !host->export_parent_window) {
        return {};
    }

    std::array<char, 256> buffer{};
    const std::size_t len = host->export_parent_window(host->context, buffer.data(), buffer.size());
    if (len == 0U || len >= buffer.size()) {
        return {};
    }
    return std::string(buffer.data(), len);
}

} // namespace

StateBatchGuard::StateBatchGuard(const PrismHostApiV1 *host) noexcept : host_(host)
{
    if (HasStateBatchApi(host_)) {
        active_ = (host_->begin_state_batch(host_->context) == 0);
    }
}

StateBatchGuard::~StateBatchGuard() noexcept
{
    if (active_ && HasStateBatchApi(host_)) {
        host_->commit_state_batch(host_->context);
    }
}

CallGuard::CallGuard(ServiceClient *client, std::uint64_t req_id) noexcept
    : client_(client), req_id_(req_id)
{
}

CallGuard::~CallGuard() noexcept
{
    Cancel();
}

CallGuard::CallGuard(CallGuard &&other) noexcept : client_(other.client_), req_id_(other.req_id_)
{
    other.client_ = nullptr;
    other.req_id_ = 0;
}

CallGuard &CallGuard::operator=(CallGuard &&other) noexcept
{
    if (this != &other) {
        Cancel();
        client_ = other.client_;
        req_id_ = other.req_id_;
        other.client_ = nullptr;
        other.req_id_ = 0;
    }
    return *this;
}

void CallGuard::Cancel() noexcept
{
    if (client_ && req_id_ != 0) {
        client_->CancelCall(req_id_);
    }
    client_ = nullptr;
    req_id_ = 0;
}

ScopedSubscription::ScopedSubscription(ServiceClient *client, std::uint64_t sub_id) noexcept
    : client_(client), sub_id_(sub_id)
{
}

ScopedSubscription::~ScopedSubscription() noexcept
{
    Unsubscribe();
}

ScopedSubscription::ScopedSubscription(ScopedSubscription &&other) noexcept
    : client_(other.client_), sub_id_(other.sub_id_)
{
    other.client_ = nullptr;
    other.sub_id_ = 0;
}

ScopedSubscription &ScopedSubscription::operator=(ScopedSubscription &&other) noexcept
{
    if (this != &other) {
        Unsubscribe();
        client_ = other.client_;
        sub_id_ = other.sub_id_;
        other.client_ = nullptr;
        other.sub_id_ = 0;
    }
    return *this;
}

void ScopedSubscription::Unsubscribe() noexcept
{
    if (client_ && sub_id_ != 0) {
        client_->Unsubscribe(sub_id_);
    }
    client_ = nullptr;
    sub_id_ = 0;
}

ServiceClient::ServiceClient(const PrismHostApiV1 *host) noexcept : host_(host)
{
}

ServiceClient::~ServiceClient() noexcept
{
    CancelAll();
}

bool ServiceClient::Available() const noexcept
{
    return HasServiceBusApi(host_);
}

std::uint64_t ServiceClient::InvokeRaw(svc::ServiceId service, std::uint32_t method_id,
                                       std::span<const std::uint8_t> payload,
                                       RawReplyHandler on_reply, int attached_fd)
{
    if (!Available()) {
        return 0;
    }

    PrismServiceCallV1 call{};
    call.struct_size = sizeof(call);
    call.service_id = static_cast<std::uint32_t>(service);
    call.method_id = method_id;
    call.flags = PRISM_SVC_FLAG_JSON_DTO_V1;
    call.payload = {payload.data(), payload.size()};
    call.attached_fd = attached_fd;

    const std::uint64_t id = host_->invoke_service(host_->context, &call);
    if (id != 0 && on_reply) {
        pending_calls_[id] = std::move(on_reply);
    }

    return id;
}

void ServiceClient::CancelCall(std::uint64_t req_id) noexcept
{
    if (req_id == 0) {
        return;
    }

    const auto it = pending_calls_.find(req_id);
    if (it != pending_calls_.end()) {
        pending_calls_.erase(it);
        if (Available()) {
            host_->cancel_service_call(host_->context, req_id);
        }
    }
}

std::uint64_t ServiceClient::SubscribeRaw(svc::ServiceId service, std::uint32_t topic_id,
                                          std::span<const std::uint8_t> filter_payload,
                                          RawEventHandler on_event)
{
    if (!Available()) {
        return 0;
    }

    const PrismServiceBytesV1 filter{filter_payload.data(), filter_payload.size()};
    const std::uint64_t id = host_->subscribe_service(
        host_->context, static_cast<std::uint32_t>(service), topic_id, filter);
    if (id != 0 && on_event) {
        subscriptions_[id] = std::move(on_event);
    }

    return id;
}

void ServiceClient::Unsubscribe(std::uint64_t sub_id) noexcept
{
    if (sub_id == 0) {
        return;
    }

    const auto it = subscriptions_.find(sub_id);
    if (it != subscriptions_.end()) {
        subscriptions_.erase(it);
        if (Available()) {
            host_->unsubscribe_service(host_->context, sub_id);
        }
    }
}

void ServiceClient::CancelAll() noexcept
{
    if (Available()) {
        for (const auto &[req_id, handler] : pending_calls_) {
            (void)handler;
            host_->cancel_service_call(host_->context, req_id);
        }

        for (const auto &[sub_id, handler] : subscriptions_) {
            (void)handler;
            host_->unsubscribe_service(host_->context, sub_id);
        }
    }

    pending_calls_.clear();
    subscriptions_.clear();
}

void ServiceClient::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    const auto it = pending_calls_.find(reply.request_id);
    if (it == pending_calls_.end()) {
        return;
    }

    auto handler = std::move(it->second);
    if ((reply.flags & PRISM_SVC_FLAG_STREAM_MORE_V1) == 0u) {
        pending_calls_.erase(it);
    }

    handler(reply);
}

void ServiceClient::OnServiceEvent(const PrismServiceEventV1 &event)
{
    const auto it = subscriptions_.find(event.subscription_id);
    if (it == subscriptions_.end()) {
        return;
    }

    const auto handler = it->second;
    handler(event);
}

CallGuard
BrokerClient::ListServices(std::function<void(ServiceResult<svc::BrokerListServicesReplyDto>)> cb)
{
    return client_.CallEmpty<svc::BrokerListServicesReplyDto>(
        svc::ServiceId::Broker, static_cast<std::uint32_t>(svc::BrokerMethod::ListServices),
        std::move(cb));
}

CallGuard BrokerClient::Describe(svc::ServiceId service,
                                 std::function<void(ServiceResult<svc::BrokerDescribeReplyDto>)> cb)
{
    return client_.Call<svc::BrokerDescribeRequestDto, svc::BrokerDescribeReplyDto>(
        svc::ServiceId::Broker, static_cast<std::uint32_t>(svc::BrokerMethod::DescribeService),
        {static_cast<std::uint32_t>(service)}, std::move(cb));
}

CallGuard
BrokerClient::GetAuditLog(std::function<void(ServiceResult<svc::BrokerAuditLogReplyDto>)> cb)
{
    return client_.CallEmpty<svc::BrokerAuditLogReplyDto>(
        svc::ServiceId::Broker, static_cast<std::uint32_t>(svc::BrokerMethod::GetAuditLog),
        std::move(cb));
}

CallGuard SettingsClient::Get(std::string key,
                              std::function<void(ServiceResult<svc::SettingsGetReplyDto>)> cb)
{
    return client_.Call<svc::SettingsKeyRequestDto, svc::SettingsGetReplyDto>(
        svc::ServiceId::Settings, static_cast<std::uint32_t>(svc::SettingsMethod::Get),
        {std::move(key)}, std::move(cb));
}

CallGuard SettingsClient::Set(std::string key, std::string value_json,
                              std::function<void(ServiceResult<svc::SettingsGetReplyDto>)> cb)
{
    return client_.Call<svc::SettingsSetRequestDto, svc::SettingsGetReplyDto>(
        svc::ServiceId::Settings, static_cast<std::uint32_t>(svc::SettingsMethod::Set),
        {std::move(key), std::move(value_json)}, std::move(cb));
}

CallGuard SettingsClient::Remove(std::string key,
                                 std::function<void(ServiceResult<svc::SettingsGetReplyDto>)> cb)
{
    return client_.Call<svc::SettingsKeyRequestDto, svc::SettingsGetReplyDto>(
        svc::ServiceId::Settings, static_cast<std::uint32_t>(svc::SettingsMethod::Remove),
        {std::move(key)}, std::move(cb));
}

CallGuard
SettingsClient::ListPrefix(std::string prefix, std::uint32_t limit,
                           std::function<void(ServiceResult<svc::SettingsListReplyDto>)> cb)
{
    return client_.Call<svc::SettingsListRequestDto, svc::SettingsListReplyDto>(
        svc::ServiceId::Settings, static_cast<std::uint32_t>(svc::SettingsMethod::ListPrefix),
        {std::move(prefix), limit}, std::move(cb));
}

ScopedSubscription
SettingsClient::SubscribeChanged(std::string prefix,
                                 std::function<void(const svc::SettingsChangedEventDto &, int)> cb)
{
    return client_.Subscribe<svc::SettingsSubscribeFilterDto, svc::SettingsChangedEventDto>(
        svc::ServiceId::Settings, static_cast<std::uint32_t>(svc::SettingsTopic::Changed),
        {std::move(prefix)}, std::move(cb));
}

CallGuard FsClient::ReadText(std::string path,
                             std::function<void(ServiceResult<svc::FsReadTextReplyDto>)> cb)
{
    return client_.Call<svc::FsPathRequestDto, svc::FsReadTextReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::ReadText),
        {std::move(path), false}, std::move(cb));
}

CallGuard FsClient::WriteAtomic(std::string path, std::string content,
                                std::function<void(ServiceResult<svc::FsWriteAtomicReplyDto>)> cb,
                                bool create_parents)
{
    return client_.Call<svc::FsWriteAtomicRequestDto, svc::FsWriteAtomicReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::WriteAtomic),
        {std::move(path), std::move(content), create_parents}, std::move(cb));
}

CallGuard FsClient::Stat(std::string path,
                         std::function<void(ServiceResult<svc::FsStatReplyDto>)> cb)
{
    return client_.Call<svc::FsPathRequestDto, svc::FsStatReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::Stat),
        {std::move(path), false}, std::move(cb));
}

CallGuard FsClient::ListDir(std::string path,
                            std::function<void(ServiceResult<svc::FsListDirReplyDto>)> cb)
{
    return client_.Call<svc::FsPathRequestDto, svc::FsListDirReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::ListDir),
        {std::move(path), false}, std::move(cb));
}

CallGuard FsClient::OpenFd(std::string path, bool writable,
                           std::function<void(ServiceResult<svc::FsOpenFdReplyDto>)> cb)
{
    return client_.Call<svc::FsPathRequestDto, svc::FsOpenFdReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::OpenFd),
        {std::move(path), writable}, std::move(cb));
}

CallGuard FsClient::ReadGrantedText(std::string grant_id,
                                    std::function<void(ServiceResult<svc::FsReadTextReplyDto>)> cb,
                                    std::string sub_path)
{
    return client_.Call<svc::FsGrantRequestDto, svc::FsReadTextReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::ReadGrantedText),
        {std::move(grant_id), std::move(sub_path), false}, std::move(cb));
}

CallGuard
FsClient::WriteGrantedAtomic(std::string grant_id, std::string content,
                             std::function<void(ServiceResult<svc::FsWriteAtomicReplyDto>)> cb,
                             std::string sub_path, bool create_parents)
{
    return client_.Call<svc::FsWriteGrantedAtomicRequestDto, svc::FsWriteAtomicReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::WriteGrantedAtomic),
        {std::move(grant_id), std::move(sub_path), std::move(content), create_parents},
        std::move(cb));
}

CallGuard FsClient::OpenGrantedFd(std::string grant_id, bool writable,
                                  std::function<void(ServiceResult<svc::FsOpenFdReplyDto>)> cb,
                                  std::string sub_path)
{
    return client_.Call<svc::FsGrantRequestDto, svc::FsOpenFdReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::OpenGrantedFd),
        {std::move(grant_id), std::move(sub_path), writable}, std::move(cb));
}

CallGuard FsClient::ListGrantedDir(std::string grant_id,
                                   std::function<void(ServiceResult<svc::FsListDirReplyDto>)> cb,
                                   std::string sub_path)
{
    return client_.Call<svc::FsGrantRequestDto, svc::FsListDirReplyDto>(
        svc::ServiceId::Fs, static_cast<std::uint32_t>(svc::FsMethod::ListGrantedDir),
        {std::move(grant_id), std::move(sub_path), false}, std::move(cb));
}

CallGuard
FileChooserClient::Open(const PrismHostApiV1 *host, svc::FileChooserOpenRequestDto req,
                        std::function<void(ServiceResult<svc::FileChooserOpenReplyDto>)> cb)
{
    if (req.parent_window.empty()) {
        req.parent_window = ExportParentHandleIfSupported(host);
    }
    return Open(std::move(req), std::move(cb));
}

CallGuard
FileChooserClient::Open(svc::FileChooserOpenRequestDto req,
                        std::function<void(ServiceResult<svc::FileChooserOpenReplyDto>)> cb)
{
    return client_.Call<svc::FileChooserOpenRequestDto, svc::FileChooserOpenReplyDto>(
        svc::ServiceId::FileChooser, static_cast<std::uint32_t>(svc::FileChooserMethod::Open), req,
        std::move(cb));
}

CallGuard
FileChooserClient::Cancel(std::uint64_t request_id,
                          std::function<void(ServiceResult<svc::FileChooserCancelReplyDto>)> cb)
{
    return client_.Call<svc::FileChooserCancelRequestDto, svc::FileChooserCancelReplyDto>(
        svc::ServiceId::FileChooser, static_cast<std::uint32_t>(svc::FileChooserMethod::Cancel),
        {request_id}, std::move(cb));
}

CallGuard SystemClient::GetInfo(std::function<void(ServiceResult<svc::SystemInfoReplyDto>)> cb)
{
    return client_.CallEmpty<svc::SystemInfoReplyDto>(
        svc::ServiceId::System, static_cast<std::uint32_t>(svc::SystemMethod::GetInfo),
        std::move(cb));
}

CallGuard
SystemClient::GetTelemetry(std::function<void(ServiceResult<svc::SystemTelemetryReplyDto>)> cb)
{
    return client_.CallEmpty<svc::SystemTelemetryReplyDto>(
        svc::ServiceId::System, static_cast<std::uint32_t>(svc::SystemMethod::GetTelemetry),
        std::move(cb));
}

CallGuard SystemClient::GetClock(std::function<void(ServiceResult<svc::SystemClockReplyDto>)> cb)
{
    return client_.CallEmpty<svc::SystemClockReplyDto>(
        svc::ServiceId::System, static_cast<std::uint32_t>(svc::SystemMethod::GetClock),
        std::move(cb));
}

CallGuard
AppsClient::ListInstalled(std::function<void(ServiceResult<svc::AppsListInstalledReplyDto>)> cb)
{
    return client_.CallEmpty<svc::AppsListInstalledReplyDto>(
        svc::ServiceId::Apps, static_cast<std::uint32_t>(svc::AppsMethod::ListInstalled),
        std::move(cb));
}

CallGuard AppsClient::Launch(std::string app_id,
                             std::function<void(ServiceResult<svc::AppsLaunchReplyDto>)> cb)
{
    return client_.Call<svc::AppsLaunchRequestDto, svc::AppsLaunchReplyDto>(
        svc::ServiceId::Apps, static_cast<std::uint32_t>(svc::AppsMethod::Launch),
        {std::move(app_id)}, std::move(cb));
}

CallGuard NetClient::HttpRequest(const svc::NetHttpRequestDto &req,
                                 std::function<void(ServiceResult<svc::NetHttpReplyDto>)> cb)
{
    return client_.Call<svc::NetHttpRequestDto, svc::NetHttpReplyDto>(
        svc::ServiceId::Net, static_cast<std::uint32_t>(svc::NetMethod::HttpRequest), req,
        std::move(cb));
}

CallGuard NetClient::GetNetworkState(std::function<void(ServiceResult<svc::NetStateReplyDto>)> cb)
{
    return client_.CallEmpty<svc::NetStateReplyDto>(
        svc::ServiceId::Net, static_cast<std::uint32_t>(svc::NetMethod::GetNetworkState),
        std::move(cb));
}

CallGuard AudioClient::GetState(std::function<void(ServiceResult<svc::AudioStateDto>)> cb)
{
    return client_.CallEmpty<svc::AudioStateDto>(
        svc::ServiceId::Audio, static_cast<std::uint32_t>(svc::AudioMethod::GetState),
        std::move(cb));
}

CallGuard AudioClient::SetVolume(double volume,
                                 std::function<void(ServiceResult<svc::AudioStateDto>)> cb)
{
    return client_.Call<svc::AudioStateDto, svc::AudioStateDto>(
        svc::ServiceId::Audio, static_cast<std::uint32_t>(svc::AudioMethod::SetVolume),
        {volume, false, {}}, std::move(cb));
}

CallGuard MediaClient::Open(const svc::MediaOpenRequestDto &req,
                            std::function<void(ServiceResult<svc::MediaPlaybackStateDto>)> cb,
                            int attached_fd)
{
    return client_.Call<svc::MediaOpenRequestDto, svc::MediaPlaybackStateDto>(
        svc::ServiceId::Media, static_cast<std::uint32_t>(svc::MediaMethod::Open), req,
        std::move(cb), attached_fd);
}

} // namespace prism::app
