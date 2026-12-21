#include "picker_window.hpp"

#include "prism/runtime/blueprint.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <iostream>
#include <utility>

namespace prism::file_picker {

namespace {

constexpr int kDialogWidth = 680;
constexpr int kOpenDialogHeight = 460;
constexpr int kSaveDialogHeight = 496;
constexpr auto kDoubleClickThreshold = std::chrono::milliseconds(400);

constexpr std::uint32_t kHidKeyF = 0x09U;
constexpr std::uint32_t kHidKeyH = 0x0BU;
constexpr std::uint32_t kHidKeyN = 0x11U;
constexpr std::uint32_t kHidKeyEnter = 0x28U;
constexpr std::uint32_t kHidKeyEscape = 0x29U;
constexpr std::uint32_t kHidKeyBackspace = 0x2AU;
constexpr std::uint32_t kHidKeyDown = 0x51U;
constexpr std::uint32_t kHidKeyUp = 0x52U;

enum class PickerSlot : std::uint32_t {
    Title = 0,
    IsSaveMode = 1,
    IsMultiMode = 2,
    IsFolderMode = 3,
    CanConfirm = 4,
    PrimaryActionLabel = 5,
    SelectionSummary = 6,
    ActiveFilterLabel = 7,
    SearchQuery = 8,
    SaveFilename = 9,
    ShowNewFolder = 10,
    NewFolderName = 11,
    HasInlineError = 12,
    InlineError = 13,
    ShowOverwriteWarning = 14,
    OverwriteMessage = 15,
    HasPinned = 16,
    HasDevices = 17,
    HasEntries = 18,
    EmptyMessage = 19,
    FilterPopupHeight = 20,
    Places = 21,
    Pinned = 22,
    Devices = 23,
    Breadcrumbs = 24,
    Entries = 25,
    Filters = 26,
};

enum class PickerAction : std::uint32_t {
    SelectPlace = 0,
    PinCurrentDir = 1,
    UnpinPlace = 2,
    SelectCrumb = 3,
    ClickEntry = 4,
    EditSearch = 5,
    EditSaveName = 6,
    ToggleNewFolder = 7,
    CancelNewFolder = 8,
    EditNewFolder = 9,
    CreateNewFolder = 10,
    OpenFilters = 11,
    SelectFilter = 12,
    Confirm = 13,
    Cancel = 14,
};

struct ParsedActionCall {
    std::uint32_t call_id{0};
    bool has_row{false};
    std::uint32_t list_slot{0};
    std::int64_t row_key{0};
};

bool ParseUnsigned(std::string_view text, std::uint32_t &out) noexcept
{
    if (text.empty()) {
        return false;
    }
    std::uint32_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return false;
    }
    out = parsed;
    return true;
}

bool ParseSigned(std::string_view text, std::int64_t &out) noexcept
{
    if (text.empty()) {
        return false;
    }
    std::int64_t parsed = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return false;
    }
    out = parsed;
    return true;
}

bool ParseActionTarget(std::string_view text, ParsedActionCall &out) noexcept
{
    constexpr std::string_view kPrefix = PRISM_LUMEN_ACTION_CALL_PREFIX;
    if (!text.starts_with(kPrefix)) {
        return false;
    }
    const std::string_view rest = text.substr(kPrefix.size());
    const std::size_t at = rest.find('@');
    if (at == std::string_view::npos) {
        out.has_row = false;
        return ParseUnsigned(rest, out.call_id);
    }
    if (!ParseUnsigned(rest.substr(0, at), out.call_id)) {
        return false;
    }
    const std::string_view row_part = rest.substr(at + 1U);
    const std::size_t colon = row_part.find(':');
    if (colon == std::string_view::npos) {
        return false;
    }
    out.has_row = true;
    return ParseUnsigned(row_part.substr(0, colon), out.list_slot) &&
           ParseSigned(row_part.substr(colon + 1U), out.row_key);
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

lumen::ListValue BuildPlacesList(const std::vector<SidebarEntry> &items)
{
    lumen::ListValue list;
    list.rows.reserve(items.size());
    for (const auto &item : items) {
        lumen::StructRow row;
        row.key = item.id;
        row.fields = {static_cast<double>(item.id), item.label, item.icon_name, item.active};
        list.rows.push_back(std::move(row));
    }
    return list;
}

lumen::ListValue BuildCrumbsList(const std::vector<CrumbItem> &items)
{
    lumen::ListValue list;
    list.rows.reserve(items.size());
    for (const auto &item : items) {
        lumen::StructRow row;
        row.key = item.id;
        row.fields = {static_cast<double>(item.id), item.label, item.is_last, item.pill_width};
        list.rows.push_back(std::move(row));
    }
    return list;
}

lumen::ListValue BuildEntriesList(const std::vector<FileEntryItem> &items)
{
    lumen::ListValue list;
    list.rows.reserve(items.size());
    for (const auto &item : items) {
        lumen::StructRow row;
        row.key = item.id;
        row.fields = {static_cast<double>(item.id),
                      item.name,
                      item.size_text,
                      item.mtime_text,
                      item.icon_name,
                      item.is_directory,
                      item.selected};
        list.rows.push_back(std::move(row));
    }
    return list;
}

lumen::ListValue BuildFiltersList(const std::vector<FilterOptionItem> &items)
{
    lumen::ListValue list;
    list.rows.reserve(items.size());
    for (const auto &item : items) {
        lumen::StructRow row;
        row.key = item.id;
        row.fields = {static_cast<double>(item.id), item.label, item.active};
        list.rows.push_back(std::move(row));
    }
    return list;
}

} // namespace

PickerWindow::PickerWindow(std::uint64_t dispatch_id,
                           const proto::file_chooser::DispatchEvent &event,
                           SidebarRegistry &sidebar,
                           std::shared_ptr<const ir::CompiledPackageIR> ir,
                           const PickerWindowConfig &config, CompletionCallback on_complete)
    : dispatch_id_(dispatch_id), event_(event), ir_(std::move(ir)), config_(config),
      on_complete_(std::move(on_complete)), model_(event, sidebar)
{
}

PickerWindow::~PickerWindow()
{
    Close();
}

void PickerWindow::BindLumenSchema()
{
    using VT = ir::ValueType;
    session_.RegisterModuleSchema(
        {
            {"title", VT::String, ""},
            {"is_save_mode", VT::Bool, ""},
            {"is_multi_mode", VT::Bool, ""},
            {"is_folder_mode", VT::Bool, ""},
            {"can_confirm", VT::Bool, ""},
            {"primary_action_label", VT::String, ""},
            {"selection_summary", VT::String, ""},
            {"active_filter_label", VT::String, ""},
            {"search_query", VT::String, ""},
            {"save_filename", VT::String, ""},
            {"show_new_folder", VT::Bool, ""},
            {"new_folder_name", VT::String, ""},
            {"has_inline_error", VT::Bool, ""},
            {"inline_error", VT::String, ""},
            {"show_overwrite_warning", VT::Bool, ""},
            {"overwrite_message", VT::String, ""},
            {"has_pinned", VT::Bool, ""},
            {"has_devices", VT::Bool, ""},
            {"has_entries", VT::Bool, ""},
            {"empty_message", VT::String, ""},
            {"filter_popup_height", VT::Number, ""},
            {"places", VT::List, "PlaceRowItem"},
            {"pinned", VT::List, "PlaceRowItem"},
            {"devices", VT::List, "PlaceRowItem"},
            {"breadcrumbs", VT::List, "CrumbRowItem"},
            {"entries", VT::List, "FileRowItem"},
            {"filters", VT::List, "FilterRowItem"},
        },
        {
            {"select_place", 1},
            {"pin_current_dir", 0},
            {"unpin_place", 1},
            {"select_crumb", 1},
            {"click_entry", 1},
            {"edit_search", 1},
            {"edit_save_name", 1},
            {"toggle_new_folder", 0},
            {"cancel_new_folder", 0},
            {"edit_new_folder", 1},
            {"create_new_folder", 0},
            {"open_filters", 0},
            {"select_filter", 1},
            {"confirm", 0},
            {"cancel", 0},
        });
}

bool PickerWindow::Open()
{
    if (opened_ || !ir_) {
        return false;
    }

    BindLumenSchema();
    const auto bound = session_.InstallIR(ir_);
    if (!bound.ok) {
        std::cerr << "prism-file-picker: InstallIR failed: " << bound.diagnostic << "\n";
        return false;
    }

    SyncModelToSession();

    sdk::ClientConfig cfg{};
    cfg.socket = config_.wayland_display;
    cfg.app_id = "prism.file_picker";
    cfg.title = model_.Title();
    cfg.font_path = config_.font_path;
    cfg.width = kDialogWidth;
    cfg.height = model_.IsSaveMode() ? kSaveDialogHeight : kOpenDialogHeight;
    cfg.dialog_mode = true;
    cfg.dialog_modal = true;
    cfg.foreign_parent_handle = event_.request.parent_window;

    app_ = std::make_unique<sdk::ClientApplication>(std::move(cfg));
    if (!app_->FrontendReady()) {
        std::cerr << "prism-file-picker: ClientApplication FrontendReady() failed (font='"
                  << config_.font_path << "')\n";
        app_.reset();
        return false;
    }

    std::string diag;
    if (!app_->ApplyTheme(config_.theme, &diag)) {
        std::cerr << "prism-file-picker: ApplyTheme failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    app_->OnAction(std::bind_front(&PickerWindow::HandleRawAction, this));
    app_->OnTextEdit(std::bind_front(&PickerWindow::HandleTextEdit, this));
    app_->OnKey(std::bind_front(&PickerWindow::HandleKey, this));
    app_->OnCloseRequested(std::bind_front(&PickerWindow::HandleCloseRequested, this));

    const auto load = app_->BeginUiLoad();
    if (!app_->OpenBlueprint(load, session_.BuildBlueprint(), &diag)) {
        std::cerr << "prism-file-picker: OpenBlueprint failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    ui_dirty_ = false;
    force_rebuild_ = false;
    pending_delta_ = {};
    opened_ = true;
    return true;
}

void PickerWindow::Close() noexcept
{
    if (app_) {
        app_->Close();
        app_.reset();
    }
    opened_ = false;
}

void PickerWindow::CollectWakeFds(std::vector<pollfd> &out) const
{
    if (app_ && !finished_) {
        app_->CollectWakeFds(out);
    }
}

bool PickerWindow::Pump()
{
    if (finished_ || !app_) {
        return false;
    }

    const bool alive = app_->Pump(0);
    FlushUi();
    if (!alive || app_->IsCloseRequested()) {
        Finish(false);
        return false;
    }
    return !finished_;
}

void PickerWindow::OnSidebarUpdated()
{
    if (finished_ || !opened_) {
        return;
    }
    model_.RefreshSidebar();
    SyncModelToSession();
    FlushUi();
}

void PickerWindow::SyncModelToSession()
{
    auto set_s = [this](PickerSlot slot, lumen::RuntimeValue val) {
        session_.SetModuleScalar(static_cast<std::uint32_t>(slot), std::move(val));
    };
    auto set_l = [this](PickerSlot slot, lumen::ListValue val) {
        session_.SetModuleList(static_cast<std::uint32_t>(slot), std::move(val));
    };

    session_.BeginStateBatch();
    set_s(PickerSlot::Title, model_.Title());
    set_s(PickerSlot::IsSaveMode, model_.IsSaveMode());
    set_s(PickerSlot::IsMultiMode, model_.IsMultiMode());
    set_s(PickerSlot::IsFolderMode, model_.IsFolderMode());
    set_s(PickerSlot::CanConfirm, model_.CanConfirm());
    set_s(PickerSlot::PrimaryActionLabel, model_.PrimaryActionLabel());
    set_s(PickerSlot::SelectionSummary, model_.SelectionSummary());
    set_s(PickerSlot::ActiveFilterLabel, model_.ActiveFilterLabel());
    set_s(PickerSlot::SearchQuery, model_.SearchQuery());
    set_s(PickerSlot::SaveFilename, model_.SaveFilename());
    set_s(PickerSlot::ShowNewFolder, model_.ShowNewFolderBar());
    set_s(PickerSlot::NewFolderName, model_.NewFolderName());
    set_s(PickerSlot::HasInlineError, !model_.InlineError().empty());
    set_s(PickerSlot::InlineError, model_.InlineError());
    set_s(PickerSlot::ShowOverwriteWarning, model_.ShowOverwriteWarning());
    set_s(PickerSlot::OverwriteMessage, model_.OverwriteMessage());
    set_s(PickerSlot::HasPinned, !model_.Pinned().empty());
    set_s(PickerSlot::HasDevices, !model_.Devices().empty());
    set_s(PickerSlot::HasEntries, !model_.Entries().empty());
    set_s(PickerSlot::EmptyMessage, model_.SearchQuery().empty()
                                        ? std::string("This folder is empty")
                                        : std::string("No matching files"));
    const double popup_h =
        std::clamp<double>(static_cast<double>(model_.Filters().size()) * 32.0 + 12.0, 44.0, 220.0);
    set_s(PickerSlot::FilterPopupHeight, popup_h);

    set_l(PickerSlot::Places, BuildPlacesList(model_.Places()));
    set_l(PickerSlot::Pinned, BuildPlacesList(model_.Pinned()));
    set_l(PickerSlot::Devices, BuildPlacesList(model_.Devices()));
    set_l(PickerSlot::Breadcrumbs, BuildCrumbsList(model_.Breadcrumbs()));
    set_l(PickerSlot::Entries, BuildEntriesList(model_.Entries()));
    set_l(PickerSlot::Filters, BuildFiltersList(model_.Filters()));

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

void PickerWindow::FlushUi()
{
    if (!ui_dirty_ || !app_ || finished_) {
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

void PickerWindow::Finish(bool accepted)
{
    if (finished_) {
        return;
    }
    finished_ = true;

    PickerCompletion completion;
    completion.dispatch_id = dispatch_id_;
    completion.accepted = accepted;
    if (accepted) {
        completion.selected_paths = model_.BuildSelectedPaths();
        if (completion.selected_paths.empty()) {
            completion.accepted = false;
        }
    }

    if (on_complete_) {
        on_complete_(std::move(completion));
    }
}

bool PickerWindow::HandleCloseRequested()
{
    Finish(false);
    return true;
}

void PickerWindow::HandleRawAction(std::string_view action)
{
    ParsedActionCall parsed{};
    if (!ParseActionTarget(action, parsed)) {
        return;
    }
    const lumen::StructRow *row =
        parsed.has_row ? session_.FindListRow(parsed.list_slot, parsed.row_key) : nullptr;
    if (const auto ev = session_.ResolveActionCall(parsed.call_id, row, std::nullopt)) {
        DispatchTypedAction(*ev);
    }
}

void PickerWindow::HandleTextEdit(std::string_view action, std::string_view text)
{
    ParsedActionCall parsed{};
    if (!ParseActionTarget(action, parsed)) {
        return;
    }
    const lumen::StructRow *row =
        parsed.has_row ? session_.FindListRow(parsed.list_slot, parsed.row_key) : nullptr;
    if (const auto ev = session_.ResolveActionCall(parsed.call_id, row, text)) {
        DispatchTypedAction(*ev);
    }
}

bool PickerWindow::HandleKey(const contracts::KeyEvent &key)
{
    ctrl_held_ = key.modifiers.control;
    if (key.state != contracts::ButtonState::Pressed) {
        return false;
    }

    if (key.physical_key == kHidKeyEscape) {
        if (model_.ShowNewFolderBar()) {
            model_.CloseNewFolderBar();
            SyncModelToSession();
            return true;
        }
        Finish(false);
        return true;
    }

    if (key.modifiers.control && key.modifiers.shift && key.physical_key == kHidKeyN) {
        model_.ToggleNewFolderBar();
        SyncModelToSession();
        return true;
    }

    if (key.modifiers.control && key.physical_key == kHidKeyH) {
        model_.ToggleHidden();
        SyncModelToSession();
        return true;
    }

    if (key.modifiers.control && key.physical_key == kHidKeyF) {
        model_.SetSearchQuery("");
        SyncModelToSession();
        return true;
    }

    if (key.physical_key == kHidKeyUp) {
        model_.MoveSelection(-1);
        SyncModelToSession();
        return true;
    }

    if (key.physical_key == kHidKeyDown) {
        model_.MoveSelection(1);
        SyncModelToSession();
        return true;
    }

    if (key.physical_key == kHidKeyEnter && !model_.ShowNewFolderBar()) {
        if (model_.ActivateSelected()) {
            Finish(true);
        } else {
            SyncModelToSession();
        }
        return true;
    }

    if (key.physical_key == kHidKeyBackspace && !model_.IsSaveMode() &&
        !model_.ShowNewFolderBar() && model_.SearchQuery().empty()) {
        model_.NavigateUp();
        SyncModelToSession();
        return true;
    }

    return false;
}

void PickerWindow::DispatchTypedAction(const lumen::TypedActionEvent &event)
{
    switch (static_cast<PickerAction>(event.module_action_index)) {
    case PickerAction::SelectPlace:
        model_.SelectPlace(ArgInt64(event.args, 0));
        SyncModelToSession();
        break;
    case PickerAction::PinCurrentDir:
        if (model_.TogglePinCurrentDirectory()) {
            SyncModelToSession();
        }
        break;
    case PickerAction::UnpinPlace:
        if (model_.UnpinPlaceById(ArgInt64(event.args, 0))) {
            SyncModelToSession();
        }
        break;
    case PickerAction::SelectCrumb:
        model_.SelectCrumb(ArgInt64(event.args, 0));
        SyncModelToSession();
        break;
    case PickerAction::ClickEntry: {
        const std::int64_t entry_id = ArgInt64(event.args, 0);
        const auto now = std::chrono::steady_clock::now();
        const bool is_double =
            (entry_id == last_clicked_entry_) && (now - last_click_time_ <= kDoubleClickThreshold);
        last_clicked_entry_ = entry_id;
        last_click_time_ = now;
        const bool should_confirm =
            model_.ClickEntry(entry_id, is_double, model_.IsMultiMode() || ctrl_held_);
        SyncModelToSession();
        if (should_confirm) {
            Finish(true);
        }
        break;
    }
    case PickerAction::EditSearch:
        model_.SetSearchQuery(ArgString(event.args, 0));
        SyncModelToSession();
        break;
    case PickerAction::EditSaveName:
        model_.SetSaveFilename(ArgString(event.args, 0));
        SyncModelToSession();
        break;
    case PickerAction::ToggleNewFolder:
        model_.ToggleNewFolderBar();
        SyncModelToSession();
        break;
    case PickerAction::CancelNewFolder:
        model_.CloseNewFolderBar();
        SyncModelToSession();
        break;
    case PickerAction::EditNewFolder:
        model_.SetNewFolderName(ArgString(event.args, 0));
        SyncModelToSession();
        break;
    case PickerAction::CreateNewFolder:
        model_.CreateNewFolder();
        SyncModelToSession();
        break;
    case PickerAction::OpenFilters:
        if (app_) {
            const auto resolved = session_.ResolvePopupActionId("open_filters");
            app_->TogglePopup(resolved ? *resolved : std::string("open_filters"));
        }
        break;
    case PickerAction::SelectFilter:
        model_.SelectFilter(ArgInt64(event.args, 0));
        if (app_) {
            app_->ClosePopup();
        }
        SyncModelToSession();
        break;
    case PickerAction::Confirm:
        if (model_.CanConfirm()) {
            Finish(true);
        }
        break;
    case PickerAction::Cancel:
        Finish(false);
        break;
    }
}

} // namespace prism::file_picker
