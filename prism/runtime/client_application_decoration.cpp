#include "client_application_p.hpp"

#include <functional>
#include <utility>

namespace prism::sdk {

bool ClientApplication::Impl::PushDecorationCommand(runtime::RenderCommand command) noexcept
{
    if (std::this_thread::get_id() != owner_thread || closed || failed || !opened_once || !bridge ||
        bridge->terminal.Reason() != runtime::TerminalReason::None) {
        return false;
    }
    try {
        if (bridge->render_commands.TryPush(std::move(command)) ==
            runtime::QueuePushResult::Accepted) {
            return true;
        }
    } catch (...) {
    }
    bridge->terminal.Fail(runtime::TerminalReason::CommandQueueFailure);
    return false;
}

std::optional<contracts::ThemeSnapshot> ClientApplication::CurrentTheme() const
{
    return impl_->theme;
}

runtime::ShapeText ClientApplication::SharedTextShaper()
{
    return std::bind_front(&Impl::ShapeText, impl_.get());
}

contracts::ResourceId ClientApplication::DefaultFontId() const noexcept
{
    return impl_->shaper.FontId();
}

bool ClientApplication::AttachDecoration(std::uint64_t node_id)
{
    if (!node_id) {
        return false;
    }
    return impl_->PushDecorationCommand(
        runtime::RenderCommand(runtime::AttachDecorationCommand{node_id}));
}

bool ClientApplication::DetachDecoration(std::uint64_t node_id)
{
    if (!node_id) {
        return false;
    }
    return impl_->PushDecorationCommand(
        runtime::RenderCommand(runtime::DetachDecorationCommand{node_id}));
}

bool ClientApplication::SubmitDecorationFrame(std::uint64_t node_id, int width, int height,
                                              int input_height,
                                              std::shared_ptr<const contracts::DisplayList> list)
{
    if (!node_id || width <= 0 || height <= 0 || !list) {
        return false;
    }
    return impl_->PushDecorationCommand(runtime::RenderCommand(
        runtime::DecorationFrameCommand{node_id, width, height, input_height, std::move(list)}));
}

bool ClientApplication::StartDecorationMove(std::uint64_t node_id, std::uint32_t serial)
{
    if (!node_id) {
        return false;
    }
    return impl_->PushDecorationCommand(
        runtime::RenderCommand(runtime::StartDecorationMoveCommand{node_id, serial}));
}

bool ClientApplication::SetSurfaceAnchorBindings(
    std::vector<contracts::SurfaceAnchorBinding> bindings)
{
    if (std::this_thread::get_id() != impl_->owner_thread || impl_->closed || impl_->failed) {
        return false;
    }
    if (bindings.size() > contracts::kMaxSurfaceAnchors) {
        bindings.resize(contracts::kMaxSurfaceAnchors);
    }
    if (impl_->anchor_bindings == bindings) {
        return true;
    }

    impl_->anchor_bindings = std::move(bindings);
    impl_->anchor_bindings_dirty = true;
    if (impl_->opened_once && impl_->scene) {
        impl_->InvalidateQueuedFrame();
        impl_->QueueRenderUpdate(false);
    }
    return true;
}

void ClientApplication::OnDecorationConfigure(
    std::function<void(std::uint64_t, int, int, int)> callback)
{
    impl_->on_decoration_configure = std::move(callback);
}

void ClientApplication::OnDecorationClosed(std::function<void(std::uint64_t)> callback)
{
    impl_->on_decoration_closed = std::move(callback);
}

void ClientApplication::OnDecorationInput(
    std::function<void(std::uint64_t, const contracts::WindowEvent &)> callback)
{
    impl_->on_decoration_input = std::move(callback);
}

} // namespace prism::sdk
