#include "immersive_gesture.hpp"
#include "shell_host_model.hpp"
#include "topbar_contract.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/app/module_adapter.hpp"
#include "prism/protocols/shell.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::topbar {

namespace {

constexpr double kAuroraActiveOpacity = 0.28;

struct OwnedSlotItem {
    std::string item_id;
    double kind{0.0};
    std::string icon_name;
    bool has_icon{false};
    std::string label;
    bool has_label{false};
    double label_motion{0.0};
    std::string sublabel;
    bool has_sublabel{false};
    std::string tooltip;
    double badge_num{0.0};
    bool has_badge{false};
    std::string badge_text;
    double tone{0.0};
    bool active{false};
    bool has_panel{false};
    bool show_divider{false};
    bool show_status_dot{false};

    ShellSlotItem AsView() const noexcept
    {
        return {item_id,      kind,     icon_name,    has_icon,  label,        has_label,
                label_motion, sublabel, has_sublabel, tooltip,   badge_num,    has_badge,
                badge_text,   tone,     active,       has_panel, show_divider, show_status_dot};
    }
};

struct OwnedPanelRow {
    std::string control_id;
    double kind{0.0};
    std::string icon_name;
    bool has_icon{false};
    std::string title;
    std::string subtitle;
    bool has_subtitle{false};
    std::string value_text;
    bool has_value{false};
    bool checked{false};
    double progress_ratio{0.0};
    double tone{0.0};
    bool can_dismiss{false};
    bool has_opt0{false};
    std::string opt0_id;
    std::string opt0_label;
    std::string opt0_value;
    std::string opt0_icon;
    bool opt0_primary{false};
    bool has_opt1{false};
    std::string opt1_id;
    std::string opt1_label;
    std::string opt1_value;
    std::string opt1_icon;
    bool opt1_primary{false};

    ShellPanelRow AsView() const noexcept
    {
        return {control_id,     kind,         icon_name,   has_icon,     title,
                subtitle,       has_subtitle, value_text,  has_value,    checked,
                progress_ratio, tone,         can_dismiss, has_opt0,     opt0_id,
                opt0_label,     opt0_value,   opt0_icon,   opt0_primary, has_opt1,
                opt1_id,        opt1_label,   opt1_value,  opt1_icon,    opt1_primary};
    }
};

bool SupportsLayout(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, control_gesture) + sizeof(host->control_gesture) &&
           host->subscribe_layout && host->control_gesture;
}

OwnedSlotItem BuildOwnedSlotItem(const proto::shell::ShellItem &src, bool show_divider)
{
    OwnedSlotItem out;
    out.item_id = src.item_id;
    out.kind = static_cast<double>(static_cast<std::uint8_t>(src.kind));
    out.icon_name = src.icon;
    out.has_icon = !src.icon.empty();
    out.label = src.label;
    out.has_label = !src.label.empty();
    out.label_motion = static_cast<double>(static_cast<std::uint8_t>(src.label_motion));
    out.sublabel = src.sublabel;
    out.has_sublabel = !src.sublabel.empty();
    out.tooltip = src.tooltip.empty() ? (src.panel_title.empty() ? src.item_id : src.panel_title)
                                      : src.tooltip;
    out.badge_num = static_cast<double>(src.badge_count);
    out.has_badge = src.badge_count > 0U;
    out.badge_text = src.badge_count > 99U ? "99+" : std::to_string(src.badge_count);
    out.tone = static_cast<double>(static_cast<std::uint8_t>(src.tone));
    out.active = src.active;
    out.has_panel = src.has_panel;
    out.show_divider = show_divider;
    out.show_status_dot =
        (src.kind == proto::shell::ItemKind::IconOnly) &&
        (src.tone == proto::shell::Tone::Success || src.tone == proto::shell::Tone::Warning ||
         src.tone == proto::shell::Tone::Danger);
    return out;
}

OwnedPanelRow BuildOwnedPanelRow(const proto::shell::PanelControl &src)
{
    OwnedPanelRow row;
    row.control_id = src.control_id;
    row.kind = static_cast<double>(static_cast<std::uint8_t>(src.kind));
    row.icon_name = src.icon;
    row.has_icon = !src.icon.empty();
    row.title = src.title;
    row.subtitle = src.subtitle;
    row.has_subtitle = !src.subtitle.empty();
    row.value_text = src.value_text;
    row.has_value = !src.value_text.empty();
    row.checked = src.checked;
    if (src.max_value > src.min_value) {
        const double ratio = (src.number_value - src.min_value) / (src.max_value - src.min_value);
        row.progress_ratio = std::clamp(ratio, 0.0, 1.0);
    }
    row.tone = static_cast<double>(static_cast<std::uint8_t>(src.tone));
    row.can_dismiss = !src.dismiss_action_id.empty();
    if (!src.options.empty()) {
        row.has_opt0 = true;
        row.opt0_id = src.options[0].id;
        row.opt0_label = src.options[0].label;
        row.opt0_value = src.options[0].value;
        row.opt0_icon = src.options[0].icon;
        row.opt0_primary = src.options[0].selected;
    }
    if (src.options.size() >= 2U) {
        row.has_opt1 = true;
        row.opt1_id = src.options[1].id;
        row.opt1_label = src.options[1].label;
        row.opt1_value = src.options[1].value;
        row.opt1_icon = src.options[1].icon;
        row.opt1_primary = src.options[1].selected;
    }
    return row;
}

void MaterializeSlotViews(const std::vector<OwnedSlotItem> &owned,
                          std::vector<ShellSlotItem> &views)
{
    views.clear();
    views.reserve(owned.size());
    for (const auto &entry : owned) {
        views.push_back(entry.AsView());
    }
}

} // namespace

class TopbarModule {
public:
    explicit TopbarModule(const PrismHostApiV1 *host)
        : host_(host), writer_(host), bus_(host), gestures_(host)
    {
        if (SupportsLayout(host_)) {
            layout_sub_ = host_->subscribe_layout(host_->context, 1);
        }

        ConnectShellBus();
    }

    void Tick(std::uint64_t)
    {
    }

    void ThemeEvent(const PrismThemeEventV1 &)
    {
    }

    void OnServiceReply(const PrismServiceReplyV1 &reply)
    {
        bus_.OnServiceReply(reply);
    }

    void OnServiceEvent(const PrismServiceEventV1 &event)
    {
        bus_.OnServiceEvent(event);
    }

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
    {
        switch (static_cast<LocalAction>(action_id)) {
        case LocalAction::OpenPanel: {
            OpenPanelPayload payload{};
            if (Contract::Decoder::DecodeOpenPanel(args, payload)) {
                HandleOpenPanel(payload.item_id);
            }
            break;
        }
        case LocalAction::PanelHeaderAction:
            if (!active_panel_item_id_.empty() && !active_header_action_id_.empty()) {
                InvokePluginAction(active_panel_item_id_, active_header_action_id_, "header_action",
                                   {});
            }
            break;
        case LocalAction::PanelToggle: {
            PanelTogglePayload payload{};
            if (Contract::Decoder::DecodePanelToggle(args, payload) &&
                !active_panel_item_id_.empty()) {
                InvokePluginAction(active_panel_item_id_, payload.control_id, "toggle", {});
            }
            break;
        }
        case LocalAction::PanelClick: {
            PanelClickPayload payload{};
            if (Contract::Decoder::DecodePanelClick(args, payload) &&
                !active_panel_item_id_.empty()) {
                InvokePluginAction(active_panel_item_id_, payload.control_id, "click", {});
            }
            break;
        }
        case LocalAction::PanelDismiss: {
            PanelDismissPayload payload{};
            if (Contract::Decoder::DecodePanelDismiss(args, payload) &&
                !active_panel_item_id_.empty()) {
                InvokePluginAction(active_panel_item_id_, payload.control_id, "dismiss", {});
            }
            break;
        }
        case LocalAction::PanelOption: {
            PanelOptionPayload payload{};
            if (Contract::Decoder::DecodePanelOption(args, payload) &&
                !active_panel_item_id_.empty()) {
                InvokePluginAction(active_panel_item_id_, payload.control_id, "option",
                                   payload.option_id);
            }
            break;
        }
        case LocalAction::Count:
            break;
        }
    }

    void LayoutState(const PrismLayoutStateV1 &state)
    {
        const std::size_t min_size =
            offsetof(PrismLayoutStateV1, boundaries_size) + sizeof(state.boundaries_size);
        if (state.struct_size < min_size || state.subscription_id != layout_sub_) {
            return;
        }

        if (state.status != 0) {
            gestures_.ResetTarget();
            return;
        }

        if (state.wm_session == gestures_.TargetSession() &&
            state.revision <= gestures_.Revision()) {
            return;
        }

        gestures_.UpdateTarget(state);

        const std::size_t ai_min = offsetof(PrismLayoutStateV1, ai_activity_label_size) +
                                   sizeof(state.ai_activity_label_size);
        if (state.struct_size >= ai_min) {
            wm_ai_active_ = (state.ai_active != 0);
            if (state.ai_activity_label && state.ai_activity_label_size > 0) {
                wm_ai_label_.assign(state.ai_activity_label, state.ai_activity_label_size);
            } else {
                wm_ai_label_.clear();
            }
        }

        PublishAiAndImmersive();
    }

    void Gesture(const PrismGestureEventV1 &event)
    {
        gestures_.HandleGesture(event);
    }

    void ControlResult(const PrismLayoutControlResultV1 &result)
    {
        gestures_.HandleControlResult(result);
    }

private:
    struct ListItemsCallback {
        TopbarModule *module{nullptr};

        void operator()(prism::app::ServiceResult<proto::shell::ListItemsReply> result) const
        {
            if (!module || !result.Ok()) {
                return;
            }
            module->model_.ResetItems(result.value.items);
            module->PublishSlots();
            if (module->active_panel_item_id_ == ShellHostModel::kIdentityPanelId) {
                module->PublishPanel(module->model_.BuildIdentityPanel());
            }
        }
    };

    struct GetPanelCallback {
        TopbarModule *module{nullptr};
        std::string requested_item_id;

        void operator()(prism::app::ServiceResult<proto::shell::GetPanelReply> result) const
        {
            if (!module || requested_item_id != module->active_panel_item_id_) {
                return;
            }
            if (result.Ok() && result.value.found) {
                module->PublishPanel(result.value.panel);
            }
        }
    };

    struct SlotEventCallback {
        TopbarModule *module{nullptr};

        void operator()(const proto::shell::SlotEvent &event, int) const
        {
            if (module) {
                module->OnSlotEvent(event);
            }
        }
    };

    struct InvokeAckCallback {
        void operator()(prism::app::ServiceResult<proto::shell::AckReply>) const
        {
        }
    };

    void ConnectShellBus()
    {
        if (!bus_.Available()) {
            return;
        }

        proto::shell::WatchSlot filter;
        filter.slot_mask = ShellHostModel::kTopbarSlotMask;
        slot_sub_ = bus_.Subscribe(filter, SlotEventCallback{this});

        proto::shell::ListItems list_req;
        list_req.slot_mask = ShellHostModel::kTopbarSlotMask;
        list_call_ = bus_.Send(list_req, ListItemsCallback{this});
    }

    void OnSlotEvent(const proto::shell::SlotEvent &event)
    {
        if (event.kind == proto::shell::SlotEventKind::PanelUpdated) {
            if (event.item_id == active_panel_item_id_) {
                RequestPanel(event.item_id);
            }
            return;
        }

        model_.ApplySlotEvent(event);
        PublishSlots();

        if (active_panel_item_id_ == ShellHostModel::kIdentityPanelId) {
            PublishPanel(model_.BuildIdentityPanel());
        } else if (event.kind == proto::shell::SlotEventKind::Removed &&
                   event.item_id == active_panel_item_id_) {
            active_panel_item_id_.clear();
        }
    }

    void HandleOpenPanel(std::string_view item_id)
    {
        active_panel_item_id_.assign(item_id);
        if (item_id == ShellHostModel::kIdentityPanelId) {
            PublishPanel(model_.BuildIdentityPanel());
            return;
        }

        if (const auto *item = model_.FindItem(item_id)) {
            proto::shell::ShellPanel placeholder;
            placeholder.item_id.assign(item_id);
            placeholder.title = item->panel_title.empty() ? item->item_id : item->panel_title;
            placeholder.width = item->panel_width > 0U ? item->panel_width : 340U;
            PublishPanel(placeholder);
        }

        InvokePluginAction(item_id, {}, "opened", {});
        RequestPanel(item_id);
    }

    void RequestPanel(std::string_view item_id)
    {
        if (!bus_.Available() || item_id.empty()) {
            return;
        }

        proto::shell::GetPanel req;
        req.item_id.assign(item_id);
        panel_call_ = bus_.Send(req, GetPanelCallback{this, req.item_id});
    }

    void InvokePluginAction(std::string_view item_id, std::string_view control_id,
                            std::string_view action, std::string_view value)
    {
        if (!bus_.Available() || item_id.empty()) {
            return;
        }

        proto::shell::InvokeAction req;
        req.item_id.assign(item_id);
        req.control_id.assign(control_id);
        req.action.assign(action);
        req.value.assign(value);
        action_call_.Release();
        action_call_ = bus_.Send(req, InvokeAckCallback{});
    }

    void PublishSlots()
    {
        left_owned_.clear();
        for (const auto &item : model_.ItemsForSlot(proto::shell::Slot::TopbarLeft)) {
            left_owned_.push_back(BuildOwnedSlotItem(item, false));
        }
        MaterializeSlotViews(left_owned_, left_buf_);

        center_owned_.clear();
        for (const auto &item : model_.ItemsForSlot(proto::shell::Slot::TopbarCenter)) {
            center_owned_.push_back(BuildOwnedSlotItem(item, false));
        }
        MaterializeSlotViews(center_owned_, center_buf_);

        right_owned_.clear();
        const auto right_items = model_.ItemsForSlot(proto::shell::Slot::TopbarRight);
        for (std::size_t i = 0; i < right_items.size(); ++i) {
            const bool show_div =
                (i > 0U) && (right_items[i].kind == proto::shell::ItemKind::BadgeIcon);
            right_owned_.push_back(BuildOwnedSlotItem(right_items[i], show_div));
        }
        MaterializeSlotViews(right_owned_, right_buf_);

        const AiPresenceState ai = model_.ComputeAiPresence(wm_ai_active_, wm_ai_label_);
        const auto batch = writer_.Batch();
        writer_.SetLeftItems(left_buf_);
        writer_.SetCenterItems(center_buf_);
        writer_.SetRightItems(right_buf_);
        writer_.SetAiActive(ai.active);
        writer_.SetAiLabel(ai.label);
        writer_.SetAiLabelMotion(static_cast<double>(static_cast<std::uint8_t>(ai.label_motion)));
        writer_.SetHasAiLabel(!ai.label.empty());
        writer_.SetAuroraPulseOpacity(ai.active ? kAuroraActiveOpacity : 0.0);
    }

    void PublishAiAndImmersive()
    {
        const AiPresenceState ai = model_.ComputeAiPresence(wm_ai_active_, wm_ai_label_);
        const auto batch = writer_.Batch();
        writer_.SetGroupImmersiveOpacity(
            gestures_.GroupMode() == PRISM_LAYOUT_GROUP_IMMERSIVE_V1 ? 1.0 : 0.0);
        writer_.SetAiActive(ai.active);
        writer_.SetAiLabel(ai.label);
        writer_.SetAiLabelMotion(static_cast<double>(static_cast<std::uint8_t>(ai.label_motion)));
        writer_.SetHasAiLabel(!ai.label.empty());
        writer_.SetAuroraPulseOpacity(ai.active ? kAuroraActiveOpacity : 0.0);
    }

    void PublishPanel(const proto::shell::ShellPanel &panel)
    {
        panel_owned_.clear();
        panel_owned_.reserve(panel.controls.size());
        for (const auto &ctrl : panel.controls) {
            panel_owned_.push_back(BuildOwnedPanelRow(ctrl));
        }

        panel_rows_buf_.clear();
        panel_rows_buf_.reserve(panel_owned_.size());
        for (const auto &entry : panel_owned_) {
            panel_rows_buf_.push_back(entry.AsView());
        }

        active_header_action_id_ = panel.header_action_id;

        const double width = static_cast<double>(
            std::clamp<std::uint32_t>(panel.width > 0U ? panel.width : 340U, 240U, 520U));
        const bool subtitle_ok = (panel.subtitle == "All systems nominal");

        const auto batch = writer_.Batch();
        writer_.SetPanelItemId(panel.item_id);
        writer_.SetPanelTitle(panel.title.empty() ? "Details" : panel.title);
        writer_.SetPanelSubtitle(panel.subtitle);
        writer_.SetHasPanelSubtitle(!panel.subtitle.empty());
        writer_.SetPanelSubtitleOk(subtitle_ok);
        writer_.SetPanelWidth(width);
        writer_.SetPanelHeaderActionId(panel.header_action_id);
        writer_.SetPanelHeaderActionLabel(panel.header_action_label);
        writer_.SetHasPanelHeaderAction(!panel.header_action_id.empty() &&
                                        !panel.header_action_label.empty());
        writer_.SetPanelControls(panel_rows_buf_);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::MessageBus bus_;
    ImmersiveGestureController gestures_;
    ShellHostModel model_;

    std::uint64_t layout_sub_{0};
    prism::app::ScopedSubscription slot_sub_;
    prism::app::CallGuard list_call_;
    prism::app::CallGuard panel_call_;
    prism::app::CallGuard action_call_;

    bool wm_ai_active_{false};
    std::string wm_ai_label_;
    std::string active_panel_item_id_;
    std::string active_header_action_id_;

    std::vector<OwnedSlotItem> left_owned_;
    std::vector<OwnedSlotItem> center_owned_;
    std::vector<OwnedSlotItem> right_owned_;
    std::vector<OwnedPanelRow> panel_owned_;

    std::vector<ShellSlotItem> left_buf_;
    std::vector<ShellSlotItem> center_buf_;
    std::vector<ShellSlotItem> right_buf_;
    std::vector<ShellPanelRow> panel_rows_buf_;
};

} // namespace prism::topbar

PRISM_REGISTER_MODULE(prism::topbar::TopbarModule, prism::topbar::Contract)
