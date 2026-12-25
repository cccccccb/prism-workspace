#include "presets_store.hpp"

#include "prism/protocols/presets_descriptor.hpp"
#include "prism/svc/service_module.hpp"

#include <utility>
#include <vector>

namespace prism::svc {

namespace {

class PresetsService final : public IServiceModule {
public:
    PresetsService(std::filesystem::path user_dir, std::vector<std::filesystem::path> system_dirs)
        : store_(std::move(user_dir), std::move(system_dirs))
    {
        store_.Load();
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return proto::presets::kServiceDescriptor;
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        const auto method = static_cast<proto::presets::Method>(ctx.method_id);
        switch (method) {
        case proto::presets::Method::List:
            HandleList(ctx);
            return;
        case proto::presets::Method::Get:
            HandleGet(ctx);
            return;
        case proto::presets::Method::Save:
            HandleSave(ctx);
            return;
        case proto::presets::Method::Delete:
            HandleDelete(ctx);
            return;
        case proto::presets::Method::SetPinned:
            HandleSetPinned(ctx);
            return;
        case proto::presets::Method::SetRecommendations:
            HandleSetRecommendations(ctx);
            return;
        }
        ctx.ReplyError(Status::NotFound, "Unknown prism.presets method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        if (ctx.topic_id != static_cast<std::uint32_t>(proto::presets::Topic::Events)) {
            return Status::NotFound;
        }
        subscribers_.push_back({ctx.client_id, ctx.sub_id, ctx.responder});
        return Status::Ok;
    }

    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override
    {
        std::erase_if(subscribers_, [client_id, sub_id](const Subscriber &sub) {
            return sub.client_id == client_id && sub.sub_id == sub_id;
        });
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        std::erase_if(subscribers_,
                      [client_id](const Subscriber &sub) { return sub.client_id == client_id; });
    }

private:
    struct Subscriber {
        ClientId client_id{0};
        std::uint64_t sub_id{0};
        ServiceResponder *responder{nullptr};
    };

    void EmitChanged(proto::presets::ChangeKind change, std::string_view preset_id)
    {
        if (subscribers_.empty()) {
            return;
        }
        proto::presets::PresetsChangedEvent ev;
        ev.revision = store_.Revision();
        ev.change = change;
        ev.preset_id = std::string(preset_id);
        const auto payload = proto::EncodeDto(ev);

        for (const auto &sub : subscribers_) {
            if (sub.responder) {
                sub.responder->EmitEvent(sub.client_id, sub.sub_id, proto::presets::kServiceId,
                                         static_cast<std::uint32_t>(proto::presets::Topic::Events),
                                         payload, static_cast<std::uint8_t>(FrameFlags::JsonDto),
                                         -1);
            }
        }
    }

    void HandleList(const ServiceCallContext &ctx)
    {
        proto::presets::ListReply reply;
        reply.revision = store_.Revision();
        reply.presets = store_.List();
        ctx.ReplyDto(reply);
    }

    void HandleGet(const ServiceCallContext &ctx)
    {
        proto::presets::Get req;
        if (!proto::DecodeDto(ctx.payload, req) || req.id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid presets.get payload");
            return;
        }

        proto::presets::GetReply reply;
        if (auto found = store_.Get(req.id)) {
            reply.found = true;
            reply.preset = std::move(*found);
        }
        ctx.ReplyDto(reply);
    }

    void HandleSave(const ServiceCallContext &ctx)
    {
        proto::presets::Save req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid presets.save payload");
            return;
        }

        proto::presets::WorkspacePreset saved;
        std::string err;
        const Status status = store_.Save(req, saved, err);
        if (status != Status::Ok) {
            ctx.ReplyError(status, err);
            return;
        }

        proto::presets::SaveReply reply;
        reply.revision = store_.Revision();
        reply.preset = saved;
        ctx.ReplyDto(reply);
        EmitChanged(proto::presets::ChangeKind::Saved, saved.id);
    }

    void HandleDelete(const ServiceCallContext &ctx)
    {
        proto::presets::Delete req;
        if (!proto::DecodeDto(ctx.payload, req) || req.id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid presets.delete payload");
            return;
        }

        std::string err;
        const Status status = store_.Delete(req.id, err);
        if (status != Status::Ok) {
            ctx.ReplyError(status, err);
            return;
        }

        proto::presets::AckReply reply;
        reply.ok = true;
        reply.revision = store_.Revision();
        ctx.ReplyDto(reply);
        EmitChanged(proto::presets::ChangeKind::Deleted, req.id);
    }

    void HandleSetPinned(const ServiceCallContext &ctx)
    {
        proto::presets::SetPinned req;
        if (!proto::DecodeDto(ctx.payload, req) || req.id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid presets.set_pinned payload");
            return;
        }

        proto::presets::WorkspacePreset updated;
        std::string err;
        const Status status = store_.SetPinned(req, updated, err);
        if (status != Status::Ok) {
            ctx.ReplyError(status, err);
            return;
        }

        proto::presets::SaveReply reply;
        reply.revision = store_.Revision();
        reply.preset = updated;
        ctx.ReplyDto(reply);
        EmitChanged(proto::presets::ChangeKind::PinChanged, updated.id);
    }

    void HandleSetRecommendations(const ServiceCallContext &ctx)
    {
        proto::presets::SetRecommendations req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid presets.set_recommendations payload");
            return;
        }

        std::string err;
        const Status status = store_.SetRecommendations(req, err);
        if (status != Status::Ok) {
            ctx.ReplyError(status, err);
            return;
        }

        proto::presets::AckReply reply;
        reply.ok = true;
        reply.revision = store_.Revision();
        ctx.ReplyDto(reply);
        EmitChanged(proto::presets::ChangeKind::RecommendationsChanged, {});
    }

    PresetsStore store_;
    std::vector<Subscriber> subscribers_;
};

} // namespace

std::unique_ptr<IServiceModule> CreatePresetsService(std::filesystem::path user_dir,
                                                     std::vector<std::filesystem::path> system_dirs)
{
    return std::make_unique<PresetsService>(std::move(user_dir), std::move(system_dirs));
}

} // namespace prism::svc
