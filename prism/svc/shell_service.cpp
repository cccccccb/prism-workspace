#include "prism/protocols/shell_descriptor.hpp"
#include "prism/svc/service_module.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxItemsPerSlot = 24U;
constexpr std::size_t kMaxControlsPerPanel = 24U;
constexpr std::size_t kMaxOptionsPerControl = 8U;
constexpr std::size_t kMaxIdLen = 64U;
constexpr std::size_t kMaxTextLen = 256U;
constexpr std::size_t kMaxSubtitleLen = 480U;
constexpr std::uint32_t kMinPanelWidth = 180U;
constexpr std::uint32_t kMaxPanelWidth = 560U;

bool ValidIdentifier(std::string_view value) noexcept
{
    if (value.empty() || value.size() > kMaxIdLen) {
        return false;
    }

    for (const char ch : value) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
        if (!ok) {
            return false;
        }
    }

    return true;
}

bool ValidSlot(proto::shell::Slot slot) noexcept
{
    return static_cast<std::uint8_t>(slot) <=
           static_cast<std::uint8_t>(proto::shell::Slot::DockRight);
}

bool ValidItemKind(proto::shell::ItemKind kind) noexcept
{
    return static_cast<std::uint8_t>(kind) <=
           static_cast<std::uint8_t>(proto::shell::ItemKind::AiFilament);
}

bool ValidTone(proto::shell::Tone tone) noexcept
{
    return static_cast<std::uint8_t>(tone) <= static_cast<std::uint8_t>(proto::shell::Tone::Ai);
}

bool ValidTextMotion(proto::shell::TextMotion mode) noexcept
{
    return static_cast<std::uint8_t>(mode) <=
           static_cast<std::uint8_t>(proto::shell::TextMotion::CrossSlide);
}

bool ValidControlKind(proto::shell::ControlKind kind) noexcept
{
    return static_cast<std::uint8_t>(kind) <=
           static_cast<std::uint8_t>(proto::shell::ControlKind::ConfirmCard);
}

std::uint32_t SlotBit(proto::shell::Slot slot) noexcept
{
    return 1U << static_cast<std::uint32_t>(slot);
}

bool MatchesSlotMask(std::uint32_t slot_mask, proto::shell::Slot slot) noexcept
{
    return slot_mask == 0U || (slot_mask & SlotBit(slot)) != 0U;
}

bool ValidShellItem(const proto::shell::ShellItem &item) noexcept
{
    if (!ValidIdentifier(item.item_id) || !ValidSlot(item.slot) || !ValidItemKind(item.kind) ||
        !ValidTone(item.tone) || !ValidTextMotion(item.label_motion)) {
        return false;
    }

    if (item.icon.size() > kMaxIdLen || item.label.size() > kMaxTextLen ||
        item.sublabel.size() > kMaxTextLen || item.tooltip.size() > kMaxTextLen ||
        item.panel_target_id.size() > kMaxIdLen || item.panel_title.size() > kMaxTextLen) {
        return false;
    }

    return true;
}

bool ValidShellPanel(const proto::shell::ShellPanel &panel) noexcept
{
    if (!ValidIdentifier(panel.item_id) || panel.title.size() > kMaxTextLen ||
        panel.subtitle.size() > kMaxTextLen || panel.header_action_id.size() > kMaxIdLen ||
        panel.header_action_label.size() > kMaxTextLen ||
        panel.footer_action_id.size() > kMaxIdLen || panel.footer_action_icon.size() > kMaxIdLen ||
        panel.footer_action_tooltip.size() > kMaxTextLen || panel.page_label.size() > kMaxTextLen ||
        panel.controls.size() > kMaxControlsPerPanel) {
        return false;
    }

    for (const auto &ctrl : panel.controls) {
        if (!ValidControlKind(ctrl.kind) || !ValidTone(ctrl.tone) ||
            ctrl.control_id.size() > kMaxIdLen || ctrl.icon.size() > kMaxIdLen ||
            ctrl.title.size() > kMaxTextLen || ctrl.subtitle.size() > kMaxSubtitleLen ||
            ctrl.value_text.size() > kMaxTextLen || ctrl.dismiss_action_id.size() > kMaxIdLen ||
            ctrl.options.size() > kMaxOptionsPerControl) {
            return false;
        }

        for (const auto &opt : ctrl.options) {
            if (!ValidIdentifier(opt.id) || opt.label.size() > kMaxTextLen ||
                opt.value.size() > kMaxTextLen || opt.icon.size() > kMaxIdLen) {
                return false;
            }
        }
    }

    return true;
}

std::uint32_t ClampPanelWidth(std::uint32_t width) noexcept
{
    if (width == 0U) {
        return 340U;
    }
    return std::clamp(width, kMinPanelWidth, kMaxPanelWidth);
}

class ShellService final : public IServiceModule {
public:
    ServiceDescriptor Descriptor() const noexcept override
    {
        return proto::shell::kServiceDescriptor;
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::shell::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 7> kHandlers = {{
            {Method::RegisterItem, &ShellService::HandleRegisterItem},
            {Method::UpdateItem, &ShellService::HandleUpdateItem},
            {Method::UpdatePanel, &ShellService::HandleUpdatePanel},
            {Method::UnregisterItem, &ShellService::HandleUnregisterItem},
            {Method::ListItems, &ShellService::HandleListItems},
            {Method::GetPanel, &ShellService::HandleGetPanel},
            {Method::InvokeAction, &ShellService::HandleInvokeAction},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown shell method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        const auto topic = static_cast<proto::shell::Topic>(ctx.topic_id);
        if (topic == proto::shell::Topic::SlotEvents) {
            proto::shell::WatchSlot filter;
            if (!ctx.filter_payload.empty() && !proto::DecodeDto(ctx.filter_payload, filter)) {
                return Status::InvalidArgument;
            }
            slot_subs_.push_back({ctx.client_id, ctx.sub_id, filter.slot_mask, ctx.responder});
            return Status::Ok;
        }

        if (topic == proto::shell::Topic::ActionEvents) {
            action_subs_.push_back({ctx.client_id, ctx.sub_id, ctx.responder});
            return Status::Ok;
        }

        return Status::NotFound;
    }

    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override
    {
        std::erase_if(slot_subs_, [client_id, sub_id](const SlotSubscription &sub) {
            return sub.client_id == client_id && sub.sub_id == sub_id;
        });
        std::erase_if(action_subs_, [client_id, sub_id](const ActionSubscription &sub) {
            return sub.client_id == client_id && sub.sub_id == sub_id;
        });
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        std::erase_if(slot_subs_, [client_id](const SlotSubscription &sub) {
            return sub.client_id == client_id;
        });
        std::erase_if(action_subs_, [client_id](const ActionSubscription &sub) {
            return sub.client_id == client_id;
        });

        std::vector<std::pair<std::string, proto::shell::Slot>> removed;
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->second.owner == client_id) {
                removed.emplace_back(it->first, it->second.item.slot);
                it = entries_.erase(it);
            } else {
                ++it;
            }
        }

        for (const auto &[item_id, slot] : removed) {
            proto::shell::SlotEvent ev;
            ev.kind = proto::shell::SlotEventKind::Removed;
            ev.item_id = item_id;
            ev.slot = slot;
            BroadcastSlotEvent(ev, SlotBit(slot));
        }
    }

private:
    using MethodHandler = void (ShellService::*)(const ServiceCallContext &);

    struct OwnedEntry {
        ClientId owner{0};
        proto::shell::ShellItem item;
        std::optional<proto::shell::ShellPanel> panel;
    };

    struct SlotSubscription {
        ClientId client_id{0};
        std::uint64_t sub_id{0};
        std::uint32_t slot_mask{0};
        ServiceResponder *responder{nullptr};
    };

    struct ActionSubscription {
        ClientId client_id{0};
        std::uint64_t sub_id{0};
        ServiceResponder *responder{nullptr};
    };

    std::size_t CountItemsInSlot(proto::shell::Slot slot) const noexcept
    {
        std::size_t total = 0U;
        for (const auto &[id, entry] : entries_) {
            (void)id;
            if (entry.item.slot == slot) {
                ++total;
            }
        }
        return total;
    }

    void BroadcastSlotEvent(const proto::shell::SlotEvent &event, std::uint32_t match_mask)
    {
        if (slot_subs_.empty()) {
            return;
        }

        const auto payload = proto::EncodeDto(event);
        const auto subs = slot_subs_;
        for (const auto &sub : subs) {
            if (!sub.responder) {
                continue;
            }
            if (sub.slot_mask != 0U && (sub.slot_mask & match_mask) == 0U) {
                continue;
            }
            sub.responder->EmitEvent(sub.client_id, sub.sub_id, proto::shell::kServiceId,
                                     static_cast<std::uint32_t>(proto::shell::Topic::SlotEvents),
                                     payload);
        }
    }

    void HandleRegisterItem(const ServiceCallContext &ctx)
    {
        proto::shell::RegisterItem req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidShellItem(req.item)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shell item registration");
            return;
        }

        req.item.panel_width = ClampPanelWidth(req.item.panel_width);

        std::uint32_t notify_mask = SlotBit(req.item.slot);
        const auto existing = entries_.find(req.item.item_id);
        if (existing != entries_.end()) {
            if (existing->second.owner != ctx.client_id) {
                ctx.ReplyError(Status::PermissionDenied, "Shell item is owned by another client");
                return;
            }
            const auto old_slot = existing->second.item.slot;
            if (old_slot != req.item.slot && CountItemsInSlot(req.item.slot) >= kMaxItemsPerSlot) {
                ctx.ReplyError(Status::Busy, "Target shell slot reached item limit");
                return;
            }
            notify_mask |= SlotBit(old_slot);
            existing->second.item = req.item;
        } else {
            if (CountItemsInSlot(req.item.slot) >= kMaxItemsPerSlot) {
                ctx.ReplyError(Status::Busy, "Target shell slot reached item limit");
                return;
            }
            OwnedEntry entry;
            entry.owner = ctx.client_id;
            entry.item = req.item;
            entries_.emplace(req.item.item_id, std::move(entry));
        }

        ctx.ReplyDto(proto::shell::RegisterReply{true, req.item.item_id});

        proto::shell::SlotEvent ev;
        ev.kind = proto::shell::SlotEventKind::Upserted;
        ev.item_id = req.item.item_id;
        ev.slot = req.item.slot;
        ev.item = std::move(req.item);
        BroadcastSlotEvent(ev, notify_mask);
    }

    void HandleUpdateItem(const ServiceCallContext &ctx)
    {
        proto::shell::UpdateItem req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidShellItem(req.item)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shell item update");
            return;
        }

        const auto it = entries_.find(req.item.item_id);
        if (it == entries_.end()) {
            ctx.ReplyError(Status::NotFound, "Shell item is not registered");
            return;
        }
        if (it->second.owner != ctx.client_id) {
            ctx.ReplyError(Status::PermissionDenied, "Cannot update shell item owned by another");
            return;
        }

        req.item.panel_width = ClampPanelWidth(req.item.panel_width);
        const auto old_slot = it->second.item.slot;
        if (old_slot != req.item.slot && CountItemsInSlot(req.item.slot) >= kMaxItemsPerSlot) {
            ctx.ReplyError(Status::Busy, "Target shell slot reached item limit");
            return;
        }

        it->second.item = req.item;
        ctx.ReplyDto(proto::shell::AckReply{true});

        proto::shell::SlotEvent ev;
        ev.kind = proto::shell::SlotEventKind::Upserted;
        ev.item_id = req.item.item_id;
        ev.slot = req.item.slot;
        ev.item = std::move(req.item);
        BroadcastSlotEvent(ev, SlotBit(old_slot) | SlotBit(ev.slot));
    }

    void HandleUpdatePanel(const ServiceCallContext &ctx)
    {
        proto::shell::UpdatePanel req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidShellPanel(req.panel)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shell panel update");
            return;
        }

        const auto it = entries_.find(req.panel.item_id);
        if (it == entries_.end()) {
            ctx.ReplyError(Status::NotFound, "Shell item is not registered");
            return;
        }
        if (it->second.owner != ctx.client_id) {
            ctx.ReplyError(Status::PermissionDenied, "Cannot update panel owned by another client");
            return;
        }

        req.panel.width = ClampPanelWidth(req.panel.width);
        const auto slot = it->second.item.slot;
        const std::string item_id = req.panel.item_id;
        it->second.panel = std::move(req.panel);
        ctx.ReplyDto(proto::shell::AckReply{true});

        proto::shell::SlotEvent ev;
        ev.kind = proto::shell::SlotEventKind::PanelUpdated;
        ev.item_id = item_id;
        ev.slot = slot;
        ev.item = it->second.item;
        BroadcastSlotEvent(ev, SlotBit(slot));
    }

    void HandleUnregisterItem(const ServiceCallContext &ctx)
    {
        proto::shell::UnregisterItem req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidIdentifier(req.item_id)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shell item id");
            return;
        }

        const auto it = entries_.find(req.item_id);
        if (it == entries_.end()) {
            ctx.ReplyDto(proto::shell::AckReply{false});
            return;
        }
        if (it->second.owner != ctx.client_id) {
            ctx.ReplyError(Status::PermissionDenied, "Cannot unregister another client's item");
            return;
        }

        const auto slot = it->second.item.slot;
        entries_.erase(it);
        ctx.ReplyDto(proto::shell::AckReply{true});

        proto::shell::SlotEvent ev;
        ev.kind = proto::shell::SlotEventKind::Removed;
        ev.item_id = std::move(req.item_id);
        ev.slot = slot;
        BroadcastSlotEvent(ev, SlotBit(slot));
    }

    void HandleListItems(const ServiceCallContext &ctx)
    {
        proto::shell::ListItems req;
        if (!ctx.payload.empty() && !proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid list_items request");
            return;
        }

        proto::shell::ListItemsReply reply;
        reply.items.reserve(entries_.size());
        for (const auto &[id, entry] : entries_) {
            (void)id;
            if (MatchesSlotMask(req.slot_mask, entry.item.slot)) {
                reply.items.push_back(entry.item);
            }
        }

        std::sort(reply.items.begin(), reply.items.end(),
                  [](const proto::shell::ShellItem &a, const proto::shell::ShellItem &b) {
                      if (a.slot != b.slot) {
                          return static_cast<std::uint8_t>(a.slot) <
                                 static_cast<std::uint8_t>(b.slot);
                      }
                      if (a.order != b.order) {
                          return a.order < b.order;
                      }
                      return a.item_id < b.item_id;
                  });

        ctx.ReplyDto(reply);
    }

    void HandleGetPanel(const ServiceCallContext &ctx)
    {
        proto::shell::GetPanel req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidIdentifier(req.item_id)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid get_panel item_id");
            return;
        }

        proto::shell::GetPanelReply reply;
        const auto it = entries_.find(req.item_id);
        if (it != entries_.end() && it->second.panel.has_value()) {
            reply.found = true;
            reply.panel = *it->second.panel;
        }

        ctx.ReplyDto(reply);
    }

    void HandleInvokeAction(const ServiceCallContext &ctx)
    {
        proto::shell::InvokeAction req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidIdentifier(req.item_id) ||
            req.control_id.size() > kMaxIdLen || req.action.empty() ||
            req.action.size() > kMaxIdLen || req.value.size() > kMaxTextLen) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shell invoke_action request");
            return;
        }

        const auto it = entries_.find(req.item_id);
        if (it == entries_.end()) {
            ctx.ReplyError(Status::NotFound, "Shell item is not registered");
            return;
        }

        const ClientId owner = it->second.owner;
        proto::shell::ActionEvent ev;
        ev.item_id = std::move(req.item_id);
        ev.control_id = std::move(req.control_id);
        ev.action = std::move(req.action);
        ev.value = std::move(req.value);
        const auto payload = proto::EncodeDto(ev);

        bool delivered = false;
        const auto subs = action_subs_;
        for (const auto &sub : subs) {
            if (sub.client_id == owner && sub.responder) {
                sub.responder->EmitEvent(
                    sub.client_id, sub.sub_id, proto::shell::kServiceId,
                    static_cast<std::uint32_t>(proto::shell::Topic::ActionEvents), payload);
                delivered = true;
            }
        }

        ctx.ReplyDto(proto::shell::AckReply{delivered});
    }

    std::unordered_map<std::string, OwnedEntry> entries_;
    std::vector<SlotSubscription> slot_subs_;
    std::vector<ActionSubscription> action_subs_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateShellService()
{
    return std::make_unique<ShellService>();
}

} // namespace prism::svc
