#include "dock_module.hpp"

#include <algorithm>
#include <array>

namespace prism::dock {

namespace {

enum class AiQuickAction : std::uint8_t {
    Unknown = 0,
    OpenSettings,
    OpenNotes,
    OpenMusic,
    ToggleDnd,
};

AiQuickAction ParseAiQuickAction(std::string_view action_id) noexcept
{
    static constexpr std::array<std::pair<std::string_view, AiQuickAction>, 4> kMap = {{
        {"ai_open_settings", AiQuickAction::OpenSettings},
        {"ai_open_notes", AiQuickAction::OpenNotes},
        {"ai_open_music", AiQuickAction::OpenMusic},
        {"ai_toggle_dnd", AiQuickAction::ToggleDnd},
    }};
    for (const auto &[key, value] : kMap) {
        if (key == action_id) {
            return value;
        }
    }
    return AiQuickAction::Unknown;
}

} // namespace

struct DockModule::GetPanelCallback {
    DockModule *module{nullptr};
    std::string item_id;

    void operator()(prism::app::ServiceResult<proto::shell::GetPanelReply> r) const
    {
        if (module && item_id == module->active_panel_item_id_ && r.Ok() && r.value.found) {
            module->PublishPanel(r.value.panel);
        }
    }
};

struct DockModule::NoopAckCallback {
    void operator()(prism::app::ServiceResult<proto::shell::AckReply>) const noexcept
    {
    }
};

struct DockModule::NoopSetCallback {
    void operator()(prism::app::ServiceResult<proto::settings::GetReply>) const noexcept
    {
    }
};

void DockModule::HandleAiAction(std::string_view action_id)
{
    switch (ParseAiQuickAction(action_id)) {
    case AiQuickAction::OpenSettings:
        LaunchById("demo_settings");
        break;
    case AiQuickAction::OpenNotes:
        LaunchById("prism_notepad");
        break;
    case AiQuickAction::OpenMusic:
        LaunchById("demo_player");
        break;
    case AiQuickAction::ToggleDnd:
        if (bus_.Available()) {
            dnd_enabled_ = !dnd_enabled_;
            proto::settings::Set req;
            req.key = std::string(kDndSettingKey);
            req.value_json = dnd_enabled_ ? "true" : "false";
            settings_set_call_ = bus_.Send(req, NoopSetCallback{});
        }
        break;
    case AiQuickAction::Unknown:
        break;
    }
}

void DockModule::OnSlotEvent(const proto::shell::SlotEvent &ev)
{
    if (ev.kind == proto::shell::SlotEventKind::PanelUpdated) {
        if (ev.item_id == active_panel_item_id_) {
            RequestPanel(ev.item_id);
        }
        return;
    }

    shell_.ApplySlotEvent(ev);
    PublishShellSlots();

    if (ev.kind == proto::shell::SlotEventKind::Removed && ev.item_id == active_panel_item_id_) {
        active_panel_item_id_.clear();
    }
}

void DockModule::HandlePageMatrix(double delta)
{
    const auto slice = shell_.BuildMatrixPage(matrix_page_);
    if (slice.page_count <= 1U) {
        matrix_page_ = 0U;
        return;
    }
    if (delta < 0.0) {
        matrix_page_ = (slice.page_index == 0U) ? (slice.page_count - 1U) : (slice.page_index - 1U);
    } else {
        matrix_page_ = (slice.page_index + 1U) % slice.page_count;
    }
    PublishShellSlots();
}

void DockModule::HandleOpenRightPanel(std::string_view item_id)
{
    std::string target_id(item_id);
    if (const auto *item = shell_.FindItem(item_id); item && !item->panel_target_id.empty()) {
        target_id = item->panel_target_id;
    }
    active_panel_item_id_ = target_id;
    if (const auto *item = shell_.FindItem(target_id)) {
        proto::shell::ShellPanel placeholder;
        placeholder.item_id = target_id;
        placeholder.width = item->panel_width > 0U ? item->panel_width : 308U;
        PublishPanel(placeholder);
    }
    InvokeShellAction(target_id, {}, "opened", {});
    RequestPanel(target_id);
}

void DockModule::RequestPanel(std::string_view item_id)
{
    if (!bus_.Available() || item_id.empty()) {
        return;
    }
    proto::shell::GetPanel req;
    req.item_id.assign(item_id);
    panel_call_ = bus_.Send(req, GetPanelCallback{this, req.item_id});
}

void DockModule::InvokeShellAction(std::string_view item_id, std::string_view control_id,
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
    action_call_ = bus_.Send(req, NoopAckCallback{});
}

void DockModule::PublishAiLens()
{
    const auto batch = writer_.Batch();
    WriteAiLens();
}

void DockModule::WriteAiLens()
{
    ai_owned_ = DockShellModel::BuildAiActions(ai_query_);
    ai_buf_.clear();
    ai_buf_.reserve(ai_owned_.size());
    for (const auto &spec : ai_owned_) {
        AiLensAction view{};
        view.action_id = spec.action_id;
        view.icon = spec.icon;
        view.title = spec.title;
        view.subtitle = spec.subtitle;
        view.badge = spec.badge;
        ai_buf_.push_back(view);
    }

    writer_.SetAiQuery(ai_query_);
    writer_.SetAiActions(ai_buf_);
}

void DockModule::PublishShellSlots()
{
    const auto batch = writer_.Batch();
    WriteShellSlots();
}

void DockModule::WriteShellSlots()
{
    left_owned_.clear();
    for (const auto &item : shell_.LeftPluginItems()) {
        left_owned_.push_back(MakeOwnedPlugin(item, false));
    }
    left_buf_.clear();
    for (const auto &entry : left_owned_) {
        left_buf_.push_back(entry.AsView());
    }

    const auto slice = shell_.BuildMatrixPage(matrix_page_);
    matrix_page_ = slice.page_index;

    matrix_row0_owned_.clear();
    for (const auto &m : slice.row0) {
        matrix_row0_owned_.push_back(MakeOwnedMatrixCell(m));
    }
    matrix_row0_buf_.clear();
    matrix_row0_buf_.reserve(matrix_row0_owned_.size());
    for (const auto &entry : matrix_row0_owned_) {
        matrix_row0_buf_.push_back(entry.AsView());
    }

    matrix_row1_owned_.clear();
    for (const auto &m : slice.row1) {
        matrix_row1_owned_.push_back(MakeOwnedMatrixCell(m));
    }
    matrix_row1_buf_.clear();
    matrix_row1_buf_.reserve(matrix_row1_owned_.size());
    for (const auto &entry : matrix_row1_owned_) {
        matrix_row1_buf_.push_back(entry.AsView());
    }

    right_panel_owned_.clear();
    const auto standalones = shell_.RightStandaloneItems();
    for (std::size_t i = 0; i < standalones.size(); ++i) {
        const bool show_div = (i > 0U) || !matrix_row0_buf_.empty();
        right_panel_owned_.push_back(MakeOwnedPlugin(standalones[i], show_div));
    }
    right_panel_buf_.clear();
    for (const auto &entry : right_panel_owned_) {
        right_panel_buf_.push_back(entry.AsView());
    }

    writer_.SetLeftPluginItems(left_buf_);
    writer_.SetRightPanelItems(right_panel_buf_);
    writer_.SetHasMatrix(!matrix_row0_buf_.empty());
    writer_.SetHasMatrixRow1(!matrix_row1_buf_.empty());
    writer_.SetHasMatrixPages(slice.page_count > 1U);
    writer_.SetHasFoldedAttention(slice.has_folded_attention);
    writer_.SetMatrixRow0(matrix_row0_buf_);
    writer_.SetMatrixRow1(matrix_row1_buf_);
}

void DockModule::PublishPanel(const proto::shell::ShellPanel &panel)
{
    panel_owned_.clear();
    panel_owned_.reserve(panel.controls.size());
    for (const auto &ctrl : panel.controls) {
        panel_owned_.push_back(MakeOwnedPanelRow(ctrl));
    }
    panel_rows_buf_.clear();
    panel_rows_buf_.reserve(panel_owned_.size());
    for (const auto &row : panel_owned_) {
        panel_rows_buf_.push_back(row.AsView());
    }

    active_header_action_id_ = panel.header_action_id;
    active_footer_action_id_ = panel.footer_action_id;
    const bool has_header_action =
        !panel.header_action_id.empty() && !panel.header_action_label.empty();
    const bool has_header = !panel.title.empty() || !panel.subtitle.empty() || has_header_action;
    const bool has_pages = panel.page_count > 1U;
    const bool has_footer_action =
        !panel.footer_action_id.empty() && !panel.footer_action_icon.empty();
    const bool has_footer = has_pages || has_footer_action;
    const double width = static_cast<double>(
        std::clamp<std::uint32_t>(panel.width > 0U ? panel.width : 292U, 180U, 460U));

    page_dots_owned_.clear();
    page_dots_buf_.clear();
    if (has_pages) {
        const std::uint32_t count = std::min<std::uint32_t>(panel.page_count, 6U);
        page_dots_owned_.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            page_dots_owned_.push_back({std::to_string(i), i == panel.page_index});
        }
        page_dots_buf_.reserve(count);
        for (const auto &dot : page_dots_owned_) {
            page_dots_buf_.push_back(dot.AsView());
        }
    }

    const auto batch = writer_.Batch();
    writer_.SetHasPanelHeader(has_header);
    writer_.SetPanelTitle(panel.title);
    writer_.SetPanelSubtitle(panel.subtitle);
    writer_.SetHasPanelSubtitle(!panel.subtitle.empty());
    writer_.SetPanelWidth(width);
    writer_.SetPanelHeaderActionLabel(panel.header_action_label);
    writer_.SetHasPanelHeaderAction(has_header_action);
    writer_.SetHasPanelFooter(has_footer);
    writer_.SetHasPanelPages(has_pages);
    writer_.SetPanelPageDots(page_dots_buf_);
    writer_.SetHasPanelFooterAction(has_footer_action);
    writer_.SetPanelFooterActionIcon(panel.footer_action_icon.empty() ? "settings"
                                                                      : panel.footer_action_icon);
    writer_.SetPanelFooterActionTooltip(
        panel.footer_action_tooltip.empty() ? "Settings" : panel.footer_action_tooltip);
    writer_.SetPanelControls(panel_rows_buf_);
}

} // namespace prism::dock
