#include "dialog_window.hpp"

#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/scene.hpp"

#include <algorithm>
#include <iostream>
#include <utility>

namespace prism::portal {

namespace {

constexpr std::uint32_t kHidKeyEnter = 0x28U;
constexpr std::uint32_t kHidKeyEscape = 0x29U;
constexpr std::uint32_t kHidKeyKeypadEnter = 0x58U;

enum class DialogSlot : std::uint32_t {
    Title = 0,
    Message = 1,
    HasMessage = 2,
    Detail = 3,
    HasDetail = 4,
    Tone = 5,
    IconName = 6,
    ShowIcon = 7,
    HasFields = 8,
    HeaderHeight = 9,
    DetailHeight = 10,
    RightActionsWidth = 11,
    Fields = 12,
    LeftActions = 13,
    RightActions = 14,
};

enum class DialogActionId : std::uint32_t {
    ClickAction = 0,
    EditField = 1,
    ToggleCheckbox = 2,
    CommitDefault = 3,
};

const lumen::StructRow *ResolveBindingRow(const lumen::LumenSession &session,
                                          const runtime::EventBinding &binding) noexcept
{
    if (!binding.has_row) {
        return nullptr;
    }
    if (const auto *row = session.FindListRowForList(binding.list_index, binding.row_key)) {
        return row;
    }
    return session.FindListRow(binding.list_slot, binding.row_key);
}

std::int64_t ArgInt64(const std::vector<lumen::RuntimeValue> &args, std::size_t index) noexcept
{
    if (index >= args.size()) {
        return 0;
    }
    if (const auto *num = std::get_if<double>(&args[index])) {
        return static_cast<std::int64_t>(*num);
    }
    return 0;
}

std::string ArgString(const std::vector<lumen::RuntimeValue> &args, std::size_t index)
{
    if (index >= args.size()) {
        return {};
    }
    if (const auto *str = std::get_if<std::string>(&args[index])) {
        return *str;
    }
    return {};
}

lumen::ListValue BuildFieldsList(const std::vector<DialogFieldItem> &items)
{
    lumen::ListValue list;
    list.rows.reserve(items.size());
    for (const auto &item : items) {
        lumen::StructRow row;
        row.key = item.key;
        const std::string a11y = !item.label.empty()
                                     ? item.label
                                     : (!item.placeholder.empty() ? item.placeholder : item.id);
        row.fields = {static_cast<double>(item.key),
                      item.label,
                      !item.label.empty(),
                      item.placeholder,
                      item.value,
                      item.is_checkbox,
                      item.checked,
                      item.has_error,
                      item.row_height,
                      a11y};
        list.rows.push_back(std::move(row));
    }
    return list;
}

lumen::ListValue BuildActionsList(const DialogModel &model,
                                  const std::vector<DialogActionItem> &items)
{
    lumen::ListValue list;
    list.rows.reserve(items.size());
    for (const auto &item : items) {
        lumen::StructRow row;
        row.key = item.key;
        row.fields = {static_cast<double>(item.key), item.label,
                      static_cast<double>(model.EffectiveVariant(item)), item.width,
                      model.IsActionEnabled(item)};
        list.rows.push_back(std::move(row));
    }
    return list;
}

} // namespace

DialogWindow::DialogWindow(std::uint64_t dispatch_id, const proto::dialog::DispatchEvent &event,
                           std::shared_ptr<const ir::CompiledPackageIR> ir,
                           const PortalWindowConfig &config, CompletionCallback on_complete)
    : dispatch_id_(dispatch_id), event_(event), ir_(std::move(ir)), config_(config),
      on_complete_(std::move(on_complete)), model_(event)
{
}

DialogWindow::~DialogWindow()
{
    Close();
}

void DialogWindow::BindLumenSchema()
{
    using VT = ir::ValueType;
    session_.RegisterModuleSchema(
        {
            {"title", VT::String, ""},
            {"message", VT::String, ""},
            {"has_message", VT::Bool, ""},
            {"detail", VT::String, ""},
            {"has_detail", VT::Bool, ""},
            {"tone", VT::Number, ""},
            {"icon_name", VT::String, ""},
            {"show_icon", VT::Bool, ""},
            {"has_fields", VT::Bool, ""},
            {"header_height", VT::Number, ""},
            {"detail_height", VT::Number, ""},
            {"right_actions_width", VT::Number, ""},
            {"fields", VT::List, "DialogFieldRow"},
            {"left_actions", VT::List, "DialogActionRow"},
            {"right_actions", VT::List, "DialogActionRow"},
        },
        {
            {"click_action", 1},
            {"edit_field", 2},
            {"toggle_checkbox", 1},
            {"commit_default", 0},
        });
}

bool DialogWindow::Open()
{
    if (opened_ || !ir_) {
        return false;
    }

    BindLumenSchema();
    const auto bound = session_.InstallIR(ir_);
    if (!bound.ok) {
        std::cerr << "prism-portal: dialog InstallIR failed: " << bound.diagnostic << "\n";
        return false;
    }

    SyncModelToSession();
    const DialogSize size = model_.RecommendedSize();

    sdk::ClientConfig cfg{};
    cfg.socket = config_.wayland_display;
    cfg.app_id = "prism.dialog";
    cfg.title = model_.Title();
    cfg.font_path = config_.font_path;
    cfg.width = size.width;
    cfg.height = size.height;
    cfg.dialog_mode = true;
    cfg.dialog_modal = true;
    cfg.foreign_parent_handle = event_.request.parent_window;

    app_ = std::make_unique<sdk::ClientApplication>(std::move(cfg));
    if (!app_->FrontendReady()) {
        std::cerr << "prism-portal: dialog ClientApplication FrontendReady() failed\n";
        app_.reset();
        return false;
    }

    std::string diag;
    if (!app_->ApplyTheme(config_.theme, &diag)) {
        std::cerr << "prism-portal: dialog ApplyTheme failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    app_->OnAction(std::bind_front(&DialogWindow::HandleActivation, this));
    app_->OnTextEdit(std::bind_front(&DialogWindow::HandleTextEdit, this));
    app_->OnKey(std::bind_front(&DialogWindow::HandleKey, this));
    app_->OnCloseRequested(std::bind_front(&DialogWindow::HandleCloseRequested, this));

    const auto load = app_->BeginUiLoad();
    if (!app_->OpenBlueprint(load, session_.BuildBlueprint(), &diag)) {
        std::cerr << "prism-portal: dialog OpenBlueprint failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    ui_dirty_ = false;
    force_rebuild_ = false;
    pending_delta_ = {};
    opened_ = true;
    return true;
}

void DialogWindow::Close() noexcept
{
    if (app_) {
        app_->Close();
        app_.reset();
    }
    opened_ = false;
}

void DialogWindow::CollectWakeFds(std::vector<pollfd> &out) const
{
    if (app_ && !finished_) {
        app_->CollectWakeFds(out);
    }
}

bool DialogWindow::Pump()
{
    if (finished_ || !app_) {
        return false;
    }

    const bool alive = app_->Pump(0);
    FlushUi();
    if (!alive || app_->IsCloseRequested()) {
        Finish(true);
        return false;
    }
    return !finished_;
}

void DialogWindow::SyncModelToSession()
{
    auto set_s = [this](DialogSlot slot, lumen::RuntimeValue val) {
        session_.SetModuleScalar(static_cast<std::uint32_t>(slot), std::move(val));
    };
    auto set_l = [this](DialogSlot slot, lumen::ListValue val) {
        session_.SetModuleList(static_cast<std::uint32_t>(slot), std::move(val));
    };

    session_.BeginStateBatch();
    set_s(DialogSlot::Title, model_.Title());
    set_s(DialogSlot::Message, model_.Message());
    set_s(DialogSlot::HasMessage, !model_.Message().empty());
    set_s(DialogSlot::Detail, model_.Detail());
    set_s(DialogSlot::HasDetail, !model_.Detail().empty());
    set_s(DialogSlot::Tone, static_cast<double>(model_.Tone()));
    set_s(DialogSlot::IconName, model_.IconName());
    set_s(DialogSlot::ShowIcon, !model_.IconName().empty());
    set_s(DialogSlot::HasFields, !model_.Fields().empty());
    set_s(DialogSlot::HeaderHeight, model_.HeaderHeight());
    set_s(DialogSlot::DetailHeight, model_.DetailHeight());
    set_s(DialogSlot::RightActionsWidth, model_.RightActionsWidth());
    set_l(DialogSlot::Fields, BuildFieldsList(model_.Fields()));
    set_l(DialogSlot::LeftActions, BuildActionsList(model_, model_.LeftActions()));
    set_l(DialogSlot::RightActions, BuildActionsList(model_, model_.RightActions()));

    const auto delta = session_.CommitStateBatch();
    if (!delta.dirty_slots.empty() || delta.structure_changed) {
        ui_dirty_ = true;
        pending_delta_.impact = pending_delta_.impact | delta.impact;
        pending_delta_.structure_changed =
            pending_delta_.structure_changed || delta.structure_changed;
        for (const std::uint32_t slot : delta.dirty_slots) {
            if (std::find(pending_delta_.dirty_slots.begin(), pending_delta_.dirty_slots.end(),
                          slot) == pending_delta_.dirty_slots.end()) {
                pending_delta_.dirty_slots.push_back(slot);
            }
        }
    }
}

void DialogWindow::FlushUi()
{
    if (!opened_ || !app_ || !ui_dirty_) {
        return;
    }

    const lumen::BatchDelta delta = std::move(pending_delta_);
    const bool rebuild = force_rebuild_ || delta.structure_changed;
    pending_delta_ = {};
    ui_dirty_ = false;
    force_rebuild_ = false;

    if (!rebuild) {
        if (const auto patches = session_.EvaluateScenePatches(delta);
            patches && app_->ApplyNodePatches(*patches)) {
            return;
        }
    }

    const auto load = app_->BeginUiLoad();
    app_->ReplaceBlueprint(load, session_.BuildBlueprint());
}

void DialogWindow::Finish(bool dismissed, std::string action_id)
{
    if (finished_) {
        return;
    }
    finished_ = true;

    DialogCompletion completion =
        model_.BuildCompletion(dispatch_id_, dismissed, std::move(action_id));
    if (on_complete_) {
        on_complete_(std::move(completion));
    }
}

void DialogWindow::TriggerDefaultAction()
{
    const auto def = model_.DefaultActionId();
    if (!def) {
        return;
    }
    if (!model_.ValidateRequiredFields()) {
        SyncModelToSession();
        return;
    }
    Finish(false, *def);
}

void DialogWindow::TriggerEscapeDismiss()
{
    if (!model_.DismissOnEscape()) {
        return;
    }
    if (const auto cancel = model_.CancelActionId()) {
        Finish(false, *cancel);
        return;
    }
    Finish(true);
}

bool DialogWindow::HandleCloseRequested()
{
    Finish(true);
    return true;
}

void DialogWindow::HandleActivation(const runtime::Activation &activation)
{
    if (activation.event.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    const lumen::StructRow *row = ResolveBindingRow(session_, activation.event);
    if (const auto ev = session_.ResolveActionCall(activation.event.target_id, row, std::nullopt)) {
        DispatchTypedAction(*ev);
    }
}

void DialogWindow::HandleTextEdit(const runtime::TextEdit &edit)
{
    if (edit.event.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    const lumen::StructRow *row = ResolveBindingRow(session_, edit.event);
    if (const auto ev = session_.ResolveActionCall(edit.event.target_id, row, edit.text)) {
        DispatchTypedAction(*ev);
    }
}

bool DialogWindow::HandleKey(const contracts::KeyEvent &key)
{
    if (key.state != contracts::ButtonState::Pressed) {
        return false;
    }

    if (key.physical_key == kHidKeyEscape) {
        TriggerEscapeDismiss();
        return true;
    }

    if (key.physical_key == kHidKeyEnter || key.physical_key == kHidKeyKeypadEnter) {
        TriggerDefaultAction();
        return true;
    }

    return false;
}

void DialogWindow::DispatchTypedAction(const lumen::TypedActionEvent &event)
{
    switch (static_cast<DialogActionId>(event.module_action_index)) {
    case DialogActionId::ClickAction: {
        const auto *action = model_.FindAction(ArgInt64(event.args, 0));
        if (!action) {
            return;
        }
        if (action->is_default && !action->is_cancel && !model_.ValidateRequiredFields()) {
            SyncModelToSession();
            return;
        }
        Finish(false, action->id);
        return;
    }
    case DialogActionId::EditField:
        if (model_.EditField(ArgInt64(event.args, 0), ArgString(event.args, 1))) {
            SyncModelToSession();
        }
        return;
    case DialogActionId::ToggleCheckbox:
        if (model_.ToggleCheckbox(ArgInt64(event.args, 0))) {
            SyncModelToSession();
        }
        return;
    case DialogActionId::CommitDefault:
        TriggerDefaultAction();
        return;
    }
}

} // namespace prism::portal
