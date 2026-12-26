#include "prism/sdk/module_session.hpp"

#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>

namespace prism::sdk {

namespace {

bool ValidDecorationKey(PrismStringViewV1 text, std::size_t limit) noexcept
{
    return text.data && text.size > 0U && text.size <= limit &&
           std::string_view(text.data, text.size).find('\0') == std::string_view::npos;
}

bool UnpackDecorationValue(const PrismValueV1 &value, DecorationSlotValue &out)
{
    switch (value.kind) {
    case PRISM_VALUE_STRING_V1:
        if (value.as.string.size > 65536U || (!value.as.string.data && value.as.string.size > 0U)) {
            return false;
        }
        out = value.as.string.size > 0U ? std::string(value.as.string.data, value.as.string.size)
                                        : std::string{};
        return std::get<std::string>(out).find('\0') == std::string::npos;
    case PRISM_VALUE_NUMBER_V1:
        if (!std::isfinite(value.as.number)) {
            return false;
        }
        out = value.as.number;
        return true;
    case PRISM_VALUE_BOOL_V1:
        if (value.as.boolean > 1U) {
            return false;
        }
        out = (value.as.boolean != 0U);
        return true;
    case PRISM_VALUE_COLOR_V1:
        out = value.as.rgba;
        return true;
    default:
        return false;
    }
}

} // namespace

void ModuleSession::SetDecorationSinks(DecorationAttachSink attach, DecorationDetachSink detach,
                                       DecorationSlotSink set_slot,
                                       DecorationStartMoveSink start_move)
{
    decoration_attach_sink_ = std::move(attach);
    decoration_detach_sink_ = std::move(detach);
    decoration_slot_sink_ = std::move(set_slot);
    decoration_start_move_sink_ = std::move(start_move);
}

void ModuleSession::DeliverDecorationAction(std::uint64_t node_id, std::string_view action,
                                            std::uint32_t serial, double local_x, double local_y,
                                            double local_w, double local_h)
{
    if (!OnOwnerThread() || closed_ || !instance_ || !node_id || action.empty()) {
        return;
    }

    const auto &api = module_.Api();
    if (api.struct_size <
            offsetof(PrismAppModuleV1, on_decoration_action) + sizeof(api.on_decoration_action) ||
        !api.on_decoration_action) {
        return;
    }
    api.on_decoration_action(instance_, node_id, {action.data(), action.size()}, serial, local_x,
                             local_y, local_w, local_h);
}

void ModuleSession::DeliverDecorationClosed(std::uint64_t node_id)
{
    if (!OnOwnerThread() || closed_ || !instance_ || !node_id) {
        return;
    }

    const auto &api = module_.Api();
    if (api.struct_size <
            offsetof(PrismAppModuleV1, on_decoration_closed) + sizeof(api.on_decoration_closed) ||
        !api.on_decoration_closed) {
        return;
    }
    api.on_decoration_closed(instance_, node_id);
}

int32_t ModuleSession::AttachDecoration(void *raw, uint64_t node_id) noexcept
{
    auto *self = static_cast<ModuleSession *>(raw);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->decoration_attach_sink_ ||
        !node_id) {
        return -1;
    }
    try {
        return self->decoration_attach_sink_(node_id) ? 0 : -1;
    } catch (...) {
        return -1;
    }
}

int32_t ModuleSession::DetachDecoration(void *raw, uint64_t node_id) noexcept
{
    auto *self = static_cast<ModuleSession *>(raw);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->decoration_detach_sink_ ||
        !node_id) {
        return -1;
    }
    try {
        return self->decoration_detach_sink_(node_id) ? 0 : -1;
    } catch (...) {
        return -1;
    }
}

int32_t ModuleSession::SetDecorationSlot(void *raw, uint64_t node_id, PrismStringViewV1 slot_name,
                                         PrismValueV1 value) noexcept
{
    auto *self = static_cast<ModuleSession *>(raw);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->decoration_slot_sink_ ||
        !node_id || !ValidDecorationKey(slot_name, 128U)) {
        return -1;
    }
    try {
        DecorationSlotValue converted;
        if (!UnpackDecorationValue(value, converted)) {
            return -1;
        }
        return self->decoration_slot_sink_(
                   node_id, std::string_view(slot_name.data, slot_name.size), std::move(converted))
                   ? 0
                   : -1;
    } catch (...) {
        return -1;
    }
}

int32_t ModuleSession::StartDecorationMove(void *raw, uint64_t node_id, uint32_t serial) noexcept
{
    auto *self = static_cast<ModuleSession *>(raw);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->decoration_start_move_sink_ ||
        !node_id) {
        return -1;
    }
    try {
        return self->decoration_start_move_sink_(node_id, serial) ? 0 : -1;
    } catch (...) {
        return -1;
    }
}

void ModuleSession::SetSurfaceAnchorBindingsSink(SurfaceAnchorBindingsSink sink)
{
    surface_anchor_bindings_sink_ = std::move(sink);
}

int32_t ModuleSession::SetSurfaceAnchorBindings(void *raw,
                                                const PrismSurfaceAnchorBindingV1 *bindings,
                                                size_t count) noexcept
{
    auto *self = static_cast<ModuleSession *>(raw);
    if (!self || !self->OnOwnerThread() || self->closed_ || !self->surface_anchor_bindings_sink_) {
        return -1;
    }
    if (count > contracts::kMaxSurfaceAnchors || (count > 0U && !bindings)) {
        return -1;
    }

    try {
        std::vector<contracts::SurfaceAnchorBinding> converted;
        converted.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const auto &item = bindings[i];
            const auto kind = static_cast<contracts::SurfaceAnchorTargetKind>(item.target_kind);
            if (!ValidDecorationKey(item.anchor_key, 128U) ||
                !contracts::ValidSurfaceAnchorTargetKind(kind) || item.target_id == 0U) {
                return -1;
            }
            converted.push_back(
                {std::string(item.anchor_key.data, item.anchor_key.size), kind, item.target_id});
        }
        return self->surface_anchor_bindings_sink_(std::move(converted)) ? 0 : -1;
    } catch (...) {
        return -1;
    }
}

} // namespace prism::sdk
