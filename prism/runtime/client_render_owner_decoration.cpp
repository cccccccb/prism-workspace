#include "client_render_owner_p.hpp"

#include <functional>
#include <variant>

namespace prism::sdk {

namespace {

struct SkiaDecorationPainter {
    const render_skia::RasterRenderer *renderer{nullptr};
    const contracts::DisplayList *list{nullptr};

    bool operator()(void *pixels, int width, int height, int stride) const
    {
        if (!renderer || !list || !renderer->Ready()) {
            return false;
        }
        return renderer->Render(*list, pixels, width, height, stride);
    }
};

} // namespace

void ClientRenderOwner::AttachDecoration(const runtime::AttachDecorationCommand &command)
{
    if (!command.node_id) {
        return;
    }

    auto existing = decorations_.find(command.node_id);
    if (existing != decorations_.end() && existing->second && !existing->second->IsClosed()) {
        return;
    }

    auto deco = std::make_unique<platform::WaylandDecoration>();
    deco->SetEventHandler(std::bind_front(&ClientRenderOwner::QueueDecorationEvent, this));
    deco->SetInputHandler(std::bind_front(&ClientRenderOwner::QueueDecorationInput, this));
    if (!deco->Open(window_, command.node_id)) {
        return;
    }
    decorations_.insert_or_assign(command.node_id, std::move(deco));
}

void ClientRenderOwner::DetachDecoration(const runtime::DetachDecorationCommand &command)
{
    auto it = decorations_.find(command.node_id);
    if (it == decorations_.end()) {
        return;
    }
    if (it->second) {
        it->second->SetEventHandler({});
        it->second->SetInputHandler({});
        it->second->Close(false);
    }
    decorations_.erase(it);
}

void ClientRenderOwner::SubmitDecorationFrame(const runtime::DecorationFrameCommand &command)
{
    if (!command.node_id || !command.display_list || !damage_commands_) {
        return;
    }

    auto it = decorations_.find(command.node_id);
    if (it == decorations_.end() || !it->second || it->second->IsClosed()) {
        return;
    }

    const SkiaDecorationPainter painter{damage_commands_.get(), command.display_list.get()};
    (void)it->second->SubmitShm(command.width, command.height, command.input_height, painter);
}

void ClientRenderOwner::StartDecorationMove(const runtime::StartDecorationMoveCommand &command)
{
    auto it = decorations_.find(command.node_id);
    if (it == decorations_.end() || !it->second || it->second->IsClosed()) {
        return;
    }
    (void)it->second->StartMove(command.serial);
}

void ClientRenderOwner::ReapClosedDecorations() noexcept
{
    for (auto it = decorations_.begin(); it != decorations_.end();) {
        if (!it->second || it->second->IsClosed()) {
            it = decorations_.erase(it);
        } else {
            ++it;
        }
    }
}

void ClientRenderOwner::CloseDecorations() noexcept
{
    for (auto &[node_id, deco] : decorations_) {
        (void)node_id;
        if (deco) {
            deco->SetEventHandler({});
            deco->SetInputHandler({});
            deco->Close(false);
        }
    }
    decorations_.clear();
}

void ClientRenderOwner::QueueDecorationEvent(const platform::WaylandDecorationEvent &event) noexcept
{
    if (const auto *cfg = std::get_if<platform::WaylandDecorationConfigure>(&event)) {
        (void)QueueEvent(runtime::RenderEvent(runtime::DecorationConfigureEvent{
            cfg->node_id, cfg->width, cfg->header_height, cfg->corner_skirt}));
        return;
    }
    if (const auto *closed = std::get_if<platform::WaylandDecorationClosed>(&event)) {
        (void)QueueEvent(runtime::RenderEvent(runtime::DecorationClosedEvent{closed->node_id}));
    }
}

void ClientRenderOwner::QueueDecorationInput(const platform::WaylandDecorationInput &input) noexcept
{
    try {
        runtime::RenderEvent wrapped(runtime::DecorationInputEvent{input.node_id, input.event});
        const auto result =
            events_.TryPushLatest(std::move(wrapped), runtime::ReplacePointerMotionTail);
        if (result == runtime::QueuePushResult::Accepted ||
            result == runtime::QueuePushResult::Replaced) {
            return;
        }
    } catch (...) {
    }
    terminal_.Fail(runtime::TerminalReason::EventQueueFailure);
}

} // namespace prism::sdk
