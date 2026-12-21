#include "prism/sdk/module_session.hpp"

#include "module_service_p.hpp"

#include <cstddef>
#include <string>
#include <utility>

namespace prism::sdk {

namespace {

struct ModuleServiceReplyForwarder {
    ModuleSession *session{nullptr};

    void operator()(const svc::Frame &frame) const;
};

struct ModuleServiceEventForwarder {
    ModuleSession *session{nullptr};

    void operator()(const svc::Frame &frame) const;
};

} // namespace

void ModuleServiceReplyForwarder::operator()(const svc::Frame &frame) const
{
    if (session) {
        session->HandleServiceReplyFrame(frame);
    }
}

void ModuleServiceEventForwarder::operator()(const svc::Frame &frame) const
{
    if (session) {
        session->HandleServiceEventFrame(frame);
    }
}

bool ModuleSession::ConnectServiceBus(std::vector<std::string> capabilities, bool privileged,
                                      const std::filesystem::path &socket_path)
{
    if (!OnOwnerThread() || closed_ || !service_) {
        return false;
    }

    service_->client.SetHandlers(ModuleServiceReplyForwarder{this},
                                 ModuleServiceEventForwarder{this});

    if (!service_->client.Connect(socket_path)) {
        service_->connected = false;
        return false;
    }

    service_->connected = true;

    proto::broker::RegisterContext ctx_req;
    ctx_req.app_id = app_id_;
    ctx_req.capabilities = std::move(capabilities);
    ctx_req.privileged = privileged;

    const auto bytes = proto::EncodeDto(ctx_req);
    service_->context_reg_req_id = service_->client.SendCall(
        proto::broker::kServiceId,
        static_cast<std::uint32_t>(proto::broker::Method::RegisterClientContext), bytes,
        static_cast<std::uint8_t>(svc::FrameFlags::JsonDto), -1);
    return service_->context_reg_req_id != 0;
}

int ModuleSession::ServiceFd() const noexcept
{
    if (!service_ || !service_->connected) {
        return -1;
    }
    return service_->client.Fd();
}

void ModuleSession::PumpServices()
{
    if (!OnOwnerThread() || closed_ || !service_ || !service_->connected) {
        return;
    }

    if (!service_->client.Pump(0)) {
        service_->connected = false;
    }
}

void ModuleSession::ShutdownServiceBus() noexcept
{
    if (!service_) {
        return;
    }

    if (service_->connected) {
        for (const auto req_id : service_->active_calls) {
            service_->client.SendCancel(req_id);
        }

        for (const auto sub_id : service_->active_subs) {
            service_->client.SendUnsubscribe(sub_id);
        }
    }

    service_->active_calls.clear();
    service_->active_subs.clear();
    service_->client.Disconnect();
    service_->connected = false;
}

void ModuleSession::HandleServiceReplyFrame(const svc::Frame &frame)
{
    if (!service_ || closed_ || !instance_) {
        return;
    }

    if (frame.header.req_id == service_->context_reg_req_id) {
        service_->context_reg_req_id = 0;
        return;
    }

    if (!svc::HasFlag(frame.header.flags, svc::FrameFlags::StreamMore)) {
        service_->active_calls.erase(frame.header.req_id);
    }

    const auto &api = module_.Api();
    if (api.struct_size <
            offsetof(PrismAppModuleV1, on_service_reply) + sizeof(api.on_service_reply) ||
        !api.on_service_reply) {
        return;
    }

    std::string diag;
    if (frame.header.status_code != PRISM_SVC_OK_V1) {
        proto::ErrorDetail err;
        if (proto::DecodeDto(frame.payload, err)) {
            diag = std::move(err.message);
        }
    }

    PrismServiceReplyV1 c_reply{};
    c_reply.struct_size = sizeof(c_reply);
    c_reply.request_id = frame.header.req_id;
    c_reply.status_code = frame.header.status_code;
    c_reply.flags = frame.header.flags;
    c_reply.payload = {frame.payload.data(), frame.payload.size()};
    c_reply.attached_fd = frame.attached_fd;
    c_reply.diagnostic = {diag.data(), diag.size()};

    api.on_service_reply(instance_, &c_reply);
}

void ModuleSession::HandleServiceEventFrame(const svc::Frame &frame)
{
    if (!service_ || closed_ || !instance_) {
        return;
    }

    const auto &api = module_.Api();
    if (api.struct_size <
            offsetof(PrismAppModuleV1, on_service_event) + sizeof(api.on_service_event) ||
        !api.on_service_event) {
        return;
    }

    PrismServiceEventV1 c_event{};
    c_event.struct_size = sizeof(c_event);
    c_event.subscription_id = frame.header.req_id;
    c_event.service_id = frame.header.service_id;
    c_event.topic_id = frame.header.method_id;
    c_event.flags = frame.header.flags;
    c_event.payload = {frame.payload.data(), frame.payload.size()};
    c_event.attached_fd = frame.attached_fd;

    api.on_service_event(instance_, &c_event);
}

uint64_t ModuleSession::InvokeService(void *context, const PrismServiceCallV1 *call) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->service_ ||
        !self->service_->connected || !call || call->struct_size < sizeof(PrismServiceCallV1)) {
        return 0;
    }

    if (call->payload.size > PRISM_SVC_MAX_PAYLOAD_BYTES) {
        return 0;
    }

    if (call->payload.size > 0 && !call->payload.data) {
        return 0;
    }

    try {
        const std::span<const std::uint8_t> bytes(call->payload.data, call->payload.size);
        const std::uint64_t req_id = self->service_->client.SendCall(
            static_cast<svc::ServiceId>(call->service_id), call->method_id, bytes,
            static_cast<std::uint8_t>(call->flags), call->attached_fd);
        if (req_id != 0) {
            self->service_->active_calls.insert(req_id);
        }
        return req_id;
    } catch (...) {
        return 0;
    }
}

int32_t ModuleSession::CancelServiceCall(void *context, uint64_t request_id) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->service_ ||
        !self->service_->connected || request_id == 0) {
        return -1;
    }

    try {
        self->service_->active_calls.erase(request_id);
        return self->service_->client.SendCancel(request_id) ? 0 : -1;
    } catch (...) {
        return -1;
    }
}

uint64_t ModuleSession::SubscribeService(void *context, uint32_t service_id, uint32_t topic_id,
                                         PrismServiceBytesV1 filter) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->service_ ||
        !self->service_->connected) {
        return 0;
    }

    if (filter.size > 0 && !filter.data) {
        return 0;
    }

    try {
        const std::span<const std::uint8_t> bytes(filter.data, filter.size);
        const std::uint64_t sub_id = self->service_->client.SendSubscribe(
            static_cast<svc::ServiceId>(service_id), topic_id, bytes,
            static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
        if (sub_id != 0) {
            self->service_->active_subs.insert(sub_id);
        }
        return sub_id;
    } catch (...) {
        return 0;
    }
}

int32_t ModuleSession::UnsubscribeService(void *context, uint64_t subscription_id) noexcept
{
    auto *self = static_cast<ModuleSession *>(context);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->service_ ||
        !self->service_->connected || subscription_id == 0) {
        return -1;
    }

    try {
        self->service_->active_subs.erase(subscription_id);
        return self->service_->client.SendUnsubscribe(subscription_id) ? 0 : -1;
    } catch (...) {
        return -1;
    }
}

} // namespace prism::sdk
