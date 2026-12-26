#pragma once

#include "prism/contracts/display_list.hpp"
#include "prism/contracts/font.hpp"
#include "prism/contracts/layer_surface.hpp"
#include "prism/runtime/frame_packet.hpp"
#include "prism/runtime/image_resources.hpp"
#include "prism/runtime/popup_frame.hpp"
#include "prism/runtime/render_resource.hpp"
#include "prism/runtime/render_worker_lifecycle.hpp"

#include <cstdint>
#include <memory>
#include <variant>

namespace prism::runtime {

// A successful UI installation changes the render baseline and must stay
// ordered relative to resource registrations and candidate frames.
struct InstallUiCommand {
    UiLoadId ui{};
};

// Discard the current candidate for this UI load without changing the last
// successfully committed pixel frame or its damage baseline. A replacement
// frame follows after the UI has combined its pending scene changes.
struct InvalidateFrameCommand {
    UiLoadId ui{};
};

// Request one preparation opportunity without constructing a candidate packet.
// Ordered before the input acknowledgement, it fences both render targets.
struct PrepareFrameCommand {
    UiLoadId ui{};
};

// The UI owns animation sampling. While enabled, a callback cannot resubmit
// the last candidate until the UI has answered the worker's frame opportunity.
struct SetAnimationSamplingCommand {
    UiLoadId ui{};
    bool active{};
};

// A null frame means that quantization produced no new visible pixels. The
// immutable root/child packet and its permit travel in this single command.
// No separately published candidate can precede or outlive this answer.
struct PreparedFrameCommand {
    UiLoadId ui{};
    RenderWorkerGeneration worker{};
    int configure_count{};
    std::uint64_t id{};
    std::shared_ptr<const FramePacket> frame;
};

enum class RenderRequestKind { Update, Redraw };

struct RequestRenderCommand {
    RenderRequestKind kind{RenderRequestKind::Update};
    bool deferred{};
};

// Acknowledge the highest ordered window event after its UI changes and preparation request
// have been published. The worker holds old visuals until this barrier arrives.
struct UiEventsProcessedCommand {
    std::uint64_t sequence{};
};

struct RegisterFontCommand {
    contracts::RegisteredFontDesc font;
};

struct RegisterImageCommand {
    ImageVersion version;
    ImageLease pixels;
};

struct ReleaseImageCommand {
    ImageVersion version;
};

// Ordered UI-to-render values. Every control is a replacement barrier;
// only adjacent answers for the same preparation permit may replace each other.
struct AcceptCloseCommand {};

struct UpdateLayerSurfaceCommand {
    contracts::LayerSurfaceConfig config;
};

struct AttachDecorationCommand {
    std::uint64_t node_id{};
};

struct DetachDecorationCommand {
    std::uint64_t node_id{};
};

struct DecorationFrameCommand {
    std::uint64_t node_id{};
    int width{};
    int height{};
    int input_height{};
    std::shared_ptr<const contracts::DisplayList> display_list;
};

struct StartDecorationMoveCommand {
    std::uint64_t node_id{};
    std::uint32_t serial{};
};

using RenderCommand =
    std::variant<InstallUiCommand, InvalidateFrameCommand, RequestRenderCommand,
                 UiEventsProcessedCommand, RegisterFontCommand, RegisterImageCommand,
                 ReleaseImageCommand, SetAnimationSamplingCommand, PrepareFrameCommand,
                 PreparedFrameCommand, RejectPopupCommand, AcceptCloseCommand,
                 UpdateLayerSurfaceCommand, AttachDecorationCommand, DetachDecorationCommand,
                 DecorationFrameCommand, StartDecorationMoveCommand>;

inline bool ReplacePreparedFrameTail(const RenderCommand &older,
                                     const RenderCommand &newer) noexcept
{
    const auto *previous = std::get_if<PreparedFrameCommand>(&older);
    const auto *current = std::get_if<PreparedFrameCommand>(&newer);
    return previous && current && previous->id && previous->id == current->id &&
           previous->ui == current->ui && previous->worker == current->worker &&
           previous->configure_count == current->configure_count && previous->frame &&
           current->frame && previous->frame->ui == current->frame->ui &&
           previous->frame->sequence <= current->frame->sequence;
}

} // namespace prism::runtime
