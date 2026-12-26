#include "chrome_module.hpp"

#include "prism/contracts/layout_template_loader.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <set>
#include <utility>

namespace prism::chrome {

namespace {

constexpr std::uint64_t kLayoutHoverDwellNs = 280'000'000ULL;
constexpr double kPopoverWidth = 356.0;
constexpr double kPopoverHeight = 198.0;
constexpr double kPreviewCardWidth = 76.0;
constexpr double kPreviewCardHeight = 48.0;
constexpr double kPreviewInset = 5.0;
constexpr double kPreviewGap = 3.0;
constexpr double kDesktopInnerGap = 12.0;

std::uint64_t NowMonotonicNs() noexcept
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch())
                                          .count());
}

std::string_view BorrowText(const char *data, std::size_t size) noexcept
{
    return (data && size > 0U) ? std::string_view(data, size) : std::string_view{};
}

} // namespace

void ChromeModule::AppsListReceiver::operator()(
    const app::ServiceResult<proto::apps::ListInstalledReply> &reply) const
{
    if (!self || !reply.Ok()) {
        return;
    }

    self->visuals_.SetInstalledApps(reply.value.apps);
    for (auto &[node_id, win] : self->tracked_windows_) {
        (void)node_id;
        const std::string resolved = self->visuals_.Resolve(win.app_id).icon;
        if (resolved != win.icon) {
            win.icon = resolved;
            if (win.attached) {
                self->PushDecorationString(win.node_id, HeaderSlot::Icon, win.icon);
            }
        }
    }
}

ChromeModule::ChromeModule(const PrismHostApiV1 *host) : host_(host), writer_(host), bus_(host)
{
    LoadTemplates();
    PublishTemplates();
    PublishOverlay();

    if (host_ &&
        host_->struct_size >=
            offsetof(PrismHostApiV1, subscribe_layout) + sizeof(host_->subscribe_layout) &&
        host_->subscribe_layout) {
        (void)host_->subscribe_layout(host_->context, 1U);
    }

    if (bus_.Available()) {
        apps_call_ = bus_.Send(proto::apps::ListInstalled{}, AppsListReceiver{this});
    }
}

void ChromeModule::LoadTemplates()
{
    catalog_ = contracts::LoadDefaultLayoutTemplateCatalog();
    template_rows_.clear();
    template_rows_.reserve(catalog_.templates.size());

    const contracts::LogicalRect preview_area{kPreviewInset, kPreviewInset,
                                              kPreviewCardWidth - (2.0 * kPreviewInset),
                                              kPreviewCardHeight - (2.0 * kPreviewInset)};

    for (const auto &tmpl : catalog_.templates) {
        OwnedTemplateRow row;
        row.id = tmpl.id;
        row.name = tmpl.name;

        const auto rects = contracts::ComputeLayoutTemplateSlots(tmpl, preview_area, kPreviewGap);
        row.slots.reserve(rects.size());
        for (const auto &rect : rects) {
            TemplateSlotCell cell{};
            cell.slot_index = static_cast<double>(rect.slot_index);
            cell.x = std::floor(rect.bounds.x);
            cell.y = std::floor(rect.bounds.y);
            cell.w = std::max(4.0, std::floor(rect.bounds.width));
            cell.h = std::max(4.0, std::floor(rect.bounds.height));
            row.slots.push_back(cell);
        }
        template_rows_.push_back(std::move(row));
    }
}

void ChromeModule::PublishTemplates()
{
    std::vector<LayoutTemplateItem> views;
    views.reserve(template_rows_.size());
    for (const auto &row : template_rows_) {
        views.push_back(row.AsView());
    }
    writer_.SetTemplates(views);
}

void ChromeModule::PublishOverlay()
{
    const auto batch = writer_.Batch();

    writer_.SetPopoverOpen(popover_open_);
    writer_.SetPopoverX(popover_x_);
    writer_.SetPopoverY(popover_y_);
    writer_.SetPopoverW(popover_w_);
    writer_.SetPopoverH(popover_h_);
    writer_.SetPopoverTitle(popover_title_);

    writer_.SetGhostVisible(ghost_visible_);
    writer_.SetGhostX(ghost_rect_.x);
    writer_.SetGhostY(ghost_rect_.y);
    writer_.SetGhostW(ghost_rect_.width);
    writer_.SetGhostH(ghost_rect_.height);

    writer_.SetFullscreenBarVisible(fullscreen_bar_visible_);
    writer_.SetFullscreenTitle(fullscreen_title_);
    writer_.SetFullscreenIcon(fullscreen_icon_);
}

void ChromeModule::PushDecorationString(std::uint64_t node_id, HeaderSlot slot,
                                        std::string_view value)
{
    if (!host_ ||
        host_->struct_size <
            offsetof(PrismHostApiV1, set_decoration_slot) + sizeof(host_->set_decoration_slot) ||
        !host_->set_decoration_slot) {
        return;
    }

    const std::string_view name = HeaderSlotName(slot);
    PrismValueV1 packed{};
    packed.kind = PRISM_VALUE_STRING_V1;
    packed.as.string = {value.data(), value.size()};
    (void)host_->set_decoration_slot(host_->context, node_id, {name.data(), name.size()}, packed);
}

void ChromeModule::PushDecorationBool(std::uint64_t node_id, HeaderSlot slot, bool value)
{
    if (!host_ ||
        host_->struct_size <
            offsetof(PrismHostApiV1, set_decoration_slot) + sizeof(host_->set_decoration_slot) ||
        !host_->set_decoration_slot) {
        return;
    }

    const std::string_view name = HeaderSlotName(slot);
    PrismValueV1 packed{};
    packed.kind = PRISM_VALUE_BOOL_V1;
    packed.as.boolean = value ? 1U : 0U;
    (void)host_->set_decoration_slot(host_->context, node_id, {name.data(), name.size()}, packed);
}

void ChromeModule::SyncDecorationSlots(TrackedWindow &win, bool force_all)
{
    if (!win.attached) {
        return;
    }
    if (force_all) {
        PushDecorationString(win.node_id, HeaderSlot::Title, win.title);
        PushDecorationString(win.node_id, HeaderSlot::Icon, win.icon);
        PushDecorationBool(win.node_id, HeaderSlot::Focused, win.focused);
        PushDecorationBool(win.node_id, HeaderSlot::PopoverOpen, win.popover_open);
        PushDecorationBool(win.node_id, HeaderSlot::LayoutHovered, win.layout_hovered);
    }
}

void ChromeModule::SendWorkspaceCommand(std::uint32_t op, std::uint64_t node_id, std::int32_t delta,
                                        std::string_view preset_id)
{
    if (!host_ ||
        host_->struct_size <
            offsetof(PrismHostApiV1, workspace_command) + sizeof(host_->workspace_command) ||
        !host_->workspace_command) {
        return;
    }

    PrismWorkspaceCommandV1 cmd{};
    cmd.struct_size = sizeof(cmd);
    cmd.op = op;
    cmd.delta = delta;
    cmd.node_id = node_id;
    cmd.preset_id = preset_id.empty() ? nullptr : preset_id.data();
    cmd.preset_id_size = preset_id.size();
    (void)host_->workspace_command(host_->context, &cmd);
}

void ChromeModule::OpenPopoverFor(std::uint64_t node_id, const PrismLogicalRectV1 &anchor_global)
{
    auto it = tracked_windows_.find(node_id);
    if (it == tracked_windows_.end()) {
        return;
    }

    if (popover_open_ && popover_node_id_ != node_id) {
        if (auto prev = tracked_windows_.find(popover_node_id_); prev != tracked_windows_.end()) {
            prev->second.popover_open = false;
            PushDecorationBool(prev->second.node_id, HeaderSlot::PopoverOpen, false);
        }
    }

    popover_open_ = true;
    popover_node_id_ = node_id;
    popover_title_ = it->second.title;
    popover_w_ = kPopoverWidth;
    popover_h_ = kPopoverHeight;

    const double anchor_cx = anchor_global.x + (anchor_global.width * 0.5);
    const double raw_x = anchor_cx - (popover_w_ * 0.5);
    const double raw_y = anchor_global.y + anchor_global.height + 6.0;

    const double min_x = output_bounds_.x + 12.0;
    const double max_x = std::max(min_x, output_bounds_.x + output_bounds_.width - popover_w_ - 12.0);
    const double min_y = output_bounds_.y + 12.0;
    const double max_y =
        std::max(min_y, output_bounds_.y + output_bounds_.height - popover_h_ - 12.0);

    popover_x_ = std::floor(std::clamp(raw_x, min_x, max_x));
    popover_y_ = std::floor(std::clamp(raw_y, min_y, max_y));
    ghost_visible_ = false;

    it->second.popover_open = true;
    PushDecorationBool(node_id, HeaderSlot::PopoverOpen, true);
    PublishOverlay();
}

void ChromeModule::ClosePopover()
{
    pending_hover_node_ = 0U;
    hover_due_ns_ = 0U;

    if (!popover_open_ && !ghost_visible_) {
        return;
    }

    if (auto it = tracked_windows_.find(popover_node_id_); it != tracked_windows_.end()) {
        if (it->second.popover_open) {
            it->second.popover_open = false;
            PushDecorationBool(it->second.node_id, HeaderSlot::PopoverOpen, false);
        }
    }

    popover_open_ = false;
    popover_node_id_ = 0U;
    ghost_visible_ = false;
    PublishOverlay();
}

void ChromeModule::LayoutState(const PrismLayoutStateV1 &state)
{
    if (state.status != 0U) {
        return;
    }

    for (std::size_t i = 0; i < state.outputs_size; ++i) {
        const auto &out = state.outputs[i];
        if (out.primary != 0U || i == 0U) {
            if (out.bounds.width > 0.0 && out.bounds.height > 0.0) {
                output_bounds_ = out.bounds;
            }
            if (out.primary != 0U) {
                break;
            }
        }
    }

    std::uint64_t active_ws = 0U;
    for (std::size_t i = 0; i < state.workspaces_size; ++i) {
        if (state.workspaces[i].active != 0U) {
            active_ws = state.workspaces[i].id;
            break;
        }
    }

    bool have_work_bounds = false;
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;

    std::set<std::uint64_t> active_decorated;
    bool next_fs_bar = false;
    std::uint64_t next_fs_node = 0U;
    std::string next_fs_title;
    std::string next_fs_icon = "layers";

    const bool has_extended =
        state.struct_size >=
        offsetof(PrismLayoutStateV1, fullscreen_node_id) + sizeof(state.fullscreen_node_id);
    if (has_extended && state.overview_active == 0U && state.fullscreen_bar_visible != 0U &&
        state.fullscreen_node_id != 0U) {
        next_fs_bar = true;
        next_fs_node = state.fullscreen_node_id;
    }

    for (std::size_t i = 0; i < state.nodes_size; ++i) {
        const auto &node = state.nodes[i];
        if (node.workspace == active_ws && node.visible != 0U && node.tile_bounds.width > 0.0 &&
            node.tile_bounds.height > 0.0 && node.fullscreen == 0U) {
            const double x0 = node.tile_bounds.x;
            const double y0 = node.tile_bounds.y;
            const double x1 = x0 + node.tile_bounds.width;
            const double y1 = y0 + node.tile_bounds.height;
            if (!have_work_bounds) {
                min_x = x0;
                min_y = y0;
                max_x = x1;
                max_y = y1;
                have_work_bounds = true;
            } else {
                min_x = std::min(min_x, x0);
                min_y = std::min(min_y, y0);
                max_x = std::max(max_x, x1);
                max_y = std::max(max_y, y1);
            }
        }

        if (node.kind != PRISM_LAYOUT_NODE_VIEW_V1) {
            continue;
        }

        const std::string_view app_id = BorrowText(node.app_id, node.app_id_size);
        const std::string_view raw_title = BorrowText(node.title, node.title_size);
        const std::string display_title =
            !raw_title.empty() ? std::string(raw_title)
                               : (!app_id.empty() ? std::string(app_id) : std::string("Window"));
        const std::string icon_name = visuals_.Resolve(app_id).icon;

        if (next_fs_bar && node.id == next_fs_node) {
            next_fs_title = display_title;
            next_fs_icon = icon_name;
        }

        if (node.workspace != active_ws || node.visible == 0U || node.fullscreen != 0U ||
            node.placeholder != 0U || node.interactive_placeholder != 0U ||
            node.header_bounds.height <= 0.0) {
            continue;
        }

        active_decorated.insert(node.id);
        auto &win = tracked_windows_[node.id];
        const bool is_new = !win.attached;
        win.node_id = node.id;
        win.header_bounds = node.header_bounds;

        const bool title_changed = is_new || (win.title != display_title);
        const bool icon_changed = is_new || (win.icon != icon_name);
        const bool focus_changed = is_new || (win.focused != (node.focused != 0U));

        win.app_id = std::string(app_id);
        win.title = display_title;
        win.icon = icon_name;
        win.focused = (node.focused != 0U);

        if (is_new && host_ &&
            host_->struct_size >=
                offsetof(PrismHostApiV1, attach_decoration) + sizeof(host_->attach_decoration) &&
            host_->attach_decoration) {
            win.attached = (host_->attach_decoration(host_->context, node.id) == 0);
            SyncDecorationSlots(win, true);
        } else if (win.attached) {
            if (title_changed) {
                PushDecorationString(win.node_id, HeaderSlot::Title, win.title);
            }
            if (icon_changed) {
                PushDecorationString(win.node_id, HeaderSlot::Icon, win.icon);
            }
            if (focus_changed) {
                PushDecorationBool(win.node_id, HeaderSlot::Focused, win.focused);
            }
        }
    }

    if (have_work_bounds && max_x > min_x && max_y > min_y) {
        work_area_ = {min_x, min_y, max_x - min_x, max_y - min_y};
    } else {
        work_area_ = {output_bounds_.x + 14.0, output_bounds_.y + 66.0,
                      std::max(320.0, output_bounds_.width - 28.0),
                      std::max(240.0, output_bounds_.height - 148.0)};
    }

    for (auto it = tracked_windows_.begin(); it != tracked_windows_.end();) {
        if (active_decorated.contains(it->first)) {
            ++it;
            continue;
        }
        if (it->second.attached && host_ &&
            host_->struct_size >=
                offsetof(PrismHostApiV1, detach_decoration) + sizeof(host_->detach_decoration) &&
            host_->detach_decoration) {
            (void)host_->detach_decoration(host_->context, it->first);
        }
        if (pending_hover_node_ == it->first) {
            pending_hover_node_ = 0U;
            hover_due_ns_ = 0U;
        }
        it = tracked_windows_.erase(it);
    }

    bool overlay_dirty = false;
    if (popover_open_ &&
        (state.overview_active != 0U || !tracked_windows_.contains(popover_node_id_))) {
        ClosePopover();
    } else if (popover_open_) {
        const auto &target = tracked_windows_.at(popover_node_id_);
        if (popover_title_ != target.title) {
            popover_title_ = target.title;
            overlay_dirty = true;
        }
    }

    if (fullscreen_bar_visible_ != next_fs_bar || fullscreen_node_id_ != next_fs_node ||
        fullscreen_title_ != next_fs_title || fullscreen_icon_ != next_fs_icon) {
        fullscreen_bar_visible_ = next_fs_bar;
        fullscreen_node_id_ = next_fs_node;
        fullscreen_title_ = std::move(next_fs_title);
        fullscreen_icon_ = std::move(next_fs_icon);
        overlay_dirty = true;
    }

    if (overlay_dirty) {
        PublishOverlay();
    }
}

void ChromeModule::Tick(std::uint64_t monotonic_ns)
{
    if (pending_hover_node_ == 0U || hover_due_ns_ == 0U || monotonic_ns < hover_due_ns_) {
        return;
    }

    const std::uint64_t node_id = pending_hover_node_;
    const PrismLogicalRectV1 anchor = pending_hover_anchor_;
    pending_hover_node_ = 0U;
    hover_due_ns_ = 0U;

    if (tracked_windows_.contains(node_id)) {
        OpenPopoverFor(node_id, anchor);
    }
}

void ChromeModule::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    bus_.OnServiceReply(reply);
}

void ChromeModule::OnServiceEvent(const PrismServiceEventV1 &event)
{
    bus_.OnServiceEvent(event);
}

void ChromeModule::OnDecorationAction(std::uint64_t node_id, std::string_view action,
                                      std::uint32_t serial, double local_x, double local_y,
                                      double local_w, double local_h)
{
    const auto parsed = ParseDecorationAction(action);
    if (!parsed) {
        return;
    }

    auto it = tracked_windows_.find(node_id);
    if (it == tracked_windows_.end()) {
        return;
    }

    const PrismLogicalRectV1 anchor_global{
        it->second.header_bounds.x + local_x,
        it->second.header_bounds.y + local_y,
        local_w > 0.0 ? local_w : 22.0,
        local_h > 0.0 ? local_h : std::max(24.0, it->second.header_bounds.height),
    };

    switch (*parsed) {
    case DecorationActionKind::StartDrag:
        ClosePopover();
        if (host_ &&
            host_->struct_size >= offsetof(PrismHostApiV1, start_decoration_move) +
                                      sizeof(host_->start_decoration_move) &&
            host_->start_decoration_move) {
            (void)host_->start_decoration_move(host_->context, node_id, serial);
        }
        return;

    case DecorationActionKind::LayoutHover:
        if (!it->second.layout_hovered) {
            it->second.layout_hovered = true;
            PushDecorationBool(node_id, HeaderSlot::LayoutHovered, true);
        }
        if (!popover_open_ || popover_node_id_ != node_id) {
            pending_hover_node_ = node_id;
            pending_hover_anchor_ = anchor_global;
            hover_due_ns_ = NowMonotonicNs() + kLayoutHoverDwellNs;
            if (host_ && host_->schedule_tick) {
                (void)host_->schedule_tick(host_->context, kLayoutHoverDwellNs);
            }
        }
        return;

    case DecorationActionKind::LayoutLeave:
        if (it->second.layout_hovered) {
            it->second.layout_hovered = false;
            PushDecorationBool(node_id, HeaderSlot::LayoutHovered, false);
        }
        if (pending_hover_node_ == node_id) {
            pending_hover_node_ = 0U;
            hover_due_ns_ = 0U;
        }
        return;

    case DecorationActionKind::LayoutClick:
        pending_hover_node_ = 0U;
        hover_due_ns_ = 0U;
        if (popover_open_ && popover_node_id_ == node_id) {
            ClosePopover();
        } else {
            OpenPopoverFor(node_id, anchor_global);
        }
        return;

    case DecorationActionKind::Minimize:
        ClosePopover();
        SendWorkspaceCommand(PRISM_WORKSPACE_MINIMIZE_NODE_V1, node_id);
        return;

    case DecorationActionKind::ToggleFullscreen:
        ClosePopover();
        SendWorkspaceCommand(PRISM_WORKSPACE_TOGGLE_FULLSCREEN_NODE_V1, node_id);
        return;

    case DecorationActionKind::Close:
        ClosePopover();
        SendWorkspaceCommand(PRISM_WORKSPACE_CLOSE_NODE_V1, node_id);
        return;
    }
}

void ChromeModule::OnDecorationClosed(std::uint64_t node_id)
{
    tracked_windows_.erase(node_id);
    if (pending_hover_node_ == node_id) {
        pending_hover_node_ = 0U;
        hover_due_ns_ = 0U;
    }
    if (popover_open_ && popover_node_id_ == node_id) {
        ClosePopover();
    }
}

void ChromeModule::OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
{
    static constexpr std::array<std::pair<LocalAction, ActionHandler>, 8> kHandlers = {{
        {LocalAction::DismissPopover, &ChromeModule::HandleDismissPopover},
        {LocalAction::PreviewSlot, &ChromeModule::HandlePreviewSlot},
        {LocalAction::ClearPreview, &ChromeModule::HandleClearPreview},
        {LocalAction::ApplySlot, &ChromeModule::HandleApplySlot},
        {LocalAction::FlipAxis, &ChromeModule::HandleFlipAxis},
        {LocalAction::Equalize, &ChromeModule::HandleEqualize},
        {LocalAction::ExitFullscreen, &ChromeModule::HandleExitFullscreen},
        {LocalAction::CloseFullscreen, &ChromeModule::HandleCloseFullscreen},
    }};

    const auto action = static_cast<LocalAction>(action_id);
    for (const auto &[key, handler] : kHandlers) {
        if (key == action) {
            (this->*handler)(args);
            return;
        }
    }
}

void ChromeModule::HandleDismissPopover(std::span<const PrismValueV1>)
{
    ClosePopover();
}

void ChromeModule::HandlePreviewSlot(std::span<const PrismValueV1> args)
{
    PreviewSlotPayload payload{};
    if (!Contract::Decoder::DecodePreviewSlot(args, payload)) {
        return;
    }

    const auto *tmpl = catalog_.FindById(payload.template_id);
    if (!tmpl) {
        return;
    }

    const contracts::LogicalRect area{work_area_.x, work_area_.y, work_area_.width,
                                      work_area_.height};
    const auto slots = contracts::ComputeLayoutTemplateSlots(*tmpl, area, kDesktopInnerGap);
    const auto idx = static_cast<std::uint32_t>(std::max(0.0, std::floor(payload.slot_index)));
    for (const auto &slot : slots) {
        if (slot.slot_index == idx) {
            ghost_visible_ = true;
            ghost_rect_ = {slot.bounds.x, slot.bounds.y, slot.bounds.width, slot.bounds.height};
            PublishOverlay();
            return;
        }
    }
}

void ChromeModule::HandleClearPreview(std::span<const PrismValueV1>)
{
    if (!ghost_visible_) {
        return;
    }
    ghost_visible_ = false;
    PublishOverlay();
}

void ChromeModule::HandleApplySlot(std::span<const PrismValueV1> args)
{
    ApplySlotPayload payload{};
    if (!Contract::Decoder::DecodeApplySlot(args, payload) || !popover_node_id_) {
        return;
    }

    const std::uint64_t target_node = popover_node_id_;
    const auto slot_index =
        static_cast<std::int32_t>(std::max(0.0, std::floor(payload.slot_index)));
    const std::string tmpl_id(payload.template_id);

    ClosePopover();
    SendWorkspaceCommand(PRISM_WORKSPACE_APPLY_TEMPLATE_SLOT_V1, target_node, slot_index, tmpl_id);
}

void ChromeModule::HandleFlipAxis(std::span<const PrismValueV1>)
{
    const std::uint64_t target_node = popover_node_id_;
    ClosePopover();
    if (target_node != 0U) {
        SendWorkspaceCommand(PRISM_WORKSPACE_FLIP_AXIS_V1, target_node);
    }
}

void ChromeModule::HandleEqualize(std::span<const PrismValueV1>)
{
    ClosePopover();
    SendWorkspaceCommand(PRISM_WORKSPACE_EQUALIZE_V1);
}

void ChromeModule::HandleExitFullscreen(std::span<const PrismValueV1>)
{
    if (fullscreen_node_id_ != 0U) {
        SendWorkspaceCommand(PRISM_WORKSPACE_TOGGLE_FULLSCREEN_NODE_V1, fullscreen_node_id_);
    }
}

void ChromeModule::HandleCloseFullscreen(std::span<const PrismValueV1>)
{
    if (fullscreen_node_id_ != 0U) {
        SendWorkspaceCommand(PRISM_WORKSPACE_CLOSE_NODE_V1, fullscreen_node_id_);
    }
}

} // namespace prism::chrome
