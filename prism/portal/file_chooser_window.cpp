#include "file_chooser_window.hpp"

#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/scene.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <utility>

namespace prism::portal {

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

enum class FileChooserSlot : std::uint32_t {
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

enum class FileChooserAction : std::uint32_t {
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

FileChooserWindow::FileChooserWindow(std::uint64_t dispatch_id,
                                     const proto::file_chooser::Open &request,
                                     std::string_view resolved_initial_dir,
                                     SidebarRegistry &sidebar,
                                     std::shared_ptr<const ir::CompiledPackageIR> ir,
                                     const PortalWindowConfig &config,
                                     CompletionCallback on_complete)
    : dispatch_id_(dispatch_id), request_(request), ir_(std::move(ir)), config_(config),
      on_complete_(std::move(on_complete)), model_(request, resolved_initial_dir, sidebar)
{
}

FileChooserWindow::~FileChooserWindow()
{
    Close();
}

void FileChooserWindow::BindLumenSchema()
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

bool FileChooserWindow::Open()
{
    if (opened_ || !ir_) {
        return false;
    }

    BindLumenSchema();
    const auto bound = session_.InstallIR(ir_);
    if (!bound.ok) {
        std::cerr << "prism-portal: InstallIR failed: " << bound.diagnostic << "\n";
        return false;
    }

    SyncModelToSession();

    sdk::ClientConfig cfg{};
    cfg.socket = config_.wayland_display;
    cfg.app_id = "prism.file_chooser";
    cfg.title = model_.Title();
    cfg.font_path = config_.font_path;
    cfg.width = kDialogWidth;
    cfg.height = model_.IsSaveMode() ? kSaveDialogHeight : kOpenDialogHeight;
    cfg.dialog_mode = true;
    cfg.dialog_modal = true;
    cfg.foreign_parent_handle = request_.parent_window;

    app_ = std::make_unique<sdk::ClientApplication>(std::move(cfg));
    if (!app_->FrontendReady()) {
        std::cerr << "prism-portal: ClientApplication FrontendReady() failed (font='"
                  << config_.font_path << "')\n";
        app_.reset();
        return false;
    }

    std::string diag;
    if (!app_->ApplyTheme(config_.theme, &diag)) {
        std::cerr << "prism-portal: ApplyTheme failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    app_->OnAction(std::bind_front(&FileChooserWindow::HandleActivation, this));
    app_->OnTextEdit(std::bind_front(&FileChooserWindow::HandleTextEdit, this));
    app_->OnKey(std::bind_front(&FileChooserWindow::HandleKey, this));
    app_->OnCloseRequested(std::bind_front(&FileChooserWindow::HandleCloseRequested, this));

    const auto load = app_->BeginUiLoad();
    if (!app_->OpenBlueprint(load, session_.BuildBlueprint(), &diag)) {
        std::cerr << "prism-portal: OpenBlueprint failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    ui_dirty_ = false;
    force_rebuild_ = false;
    pending_delta_ = {};
    opened_ = true;
    return true;
}

void FileChooserWindow::Close() noexcept
{
    if (app_) {
        app_->Close();
        app_.reset();
    }
    opened_ = false;
}

void FileChooserWindow::CollectWakeFds(std::vector<pollfd> &out) const
{
    if (app_ && !finished_) {
        app_->CollectWakeFds(out);
    }
}

bool FileChooserWindow::Pump()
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

void FileChooserWindow::OnSidebarUpdated()
{
    if (finished_ || !opened_) {
        return;
    }
    model_.RefreshSidebar();
    SyncModelToSession();
    FlushUi();
}

void FileChooserWindow::SyncModelToSession()
{
    auto set_s = [this](FileChooserSlot slot, lumen::RuntimeValue val) {
        session_.SetModuleScalar(static_cast<std::uint32_t>(slot), std::move(val));
    };
    auto set_l = [this](FileChooserSlot slot, lumen::ListValue val) {
        session_.SetModuleList(static_cast<std::uint32_t>(slot), std::move(val));
    };

    session_.BeginStateBatch();
    set_s(FileChooserSlot::Title, model_.Title());
    set_s(FileChooserSlot::IsSaveMode, model_.IsSaveMode());
    set_s(FileChooserSlot::IsMultiMode, model_.IsMultiMode());
    set_s(FileChooserSlot::IsFolderMode, model_.IsFolderMode());
    set_s(FileChooserSlot::CanConfirm, model_.CanConfirm());
    set_s(FileChooserSlot::PrimaryActionLabel, model_.PrimaryActionLabel());
    set_s(FileChooserSlot::SelectionSummary, model_.SelectionSummary());
    set_s(FileChooserSlot::ActiveFilterLabel, model_.ActiveFilterLabel());
    set_s(FileChooserSlot::SearchQuery, model_.SearchQuery());
    set_s(FileChooserSlot::SaveFilename, model_.SaveFilename());
    set_s(FileChooserSlot::ShowNewFolder, model_.ShowNewFolderBar());
    set_s(FileChooserSlot::NewFolderName, model_.NewFolderName());
    set_s(FileChooserSlot::HasInlineError, !model_.InlineError().empty());
    set_s(FileChooserSlot::InlineError, model_.InlineError());
    set_s(FileChooserSlot::ShowOverwriteWarning, model_.ShowOverwriteWarning());
    set_s(FileChooserSlot::OverwriteMessage, model_.OverwriteMessage());
    set_s(FileChooserSlot::HasPinned, !model_.Pinned().empty());
    set_s(FileChooserSlot::HasDevices, !model_.Devices().empty());
    set_s(FileChooserSlot::HasEntries, !model_.Entries().empty());
    set_s(FileChooserSlot::EmptyMessage, model_.SearchQuery().empty()
                                             ? std::string("This folder is empty")
                                             : std::string("No matching files"));
    const double popup_h =
        std::clamp<double>(static_cast<double>(model_.Filters().size()) * 32.0 + 12.0, 44.0, 220.0);
    set_s(FileChooserSlot::FilterPopupHeight, popup_h);

    set_l(FileChooserSlot::Places, BuildPlacesList(model_.Places()));
    set_l(FileChooserSlot::Pinned, BuildPlacesList(model_.Pinned()));
    set_l(FileChooserSlot::Devices, BuildPlacesList(model_.Devices()));
    set_l(FileChooserSlot::Breadcrumbs, BuildCrumbsList(model_.Breadcrumbs()));
    set_l(FileChooserSlot::Entries, BuildEntriesList(model_.Entries()));
    set_l(FileChooserSlot::Filters, BuildFiltersList(model_.Filters()));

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

void FileChooserWindow::FlushUi()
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

void FileChooserWindow::Finish(bool accepted)
{
    if (finished_) {
        return;
    }
    finished_ = true;

    FileChooserCompletion completion;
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

bool FileChooserWindow::HandleCloseRequested()
{
    Finish(false);
    return true;
}

void FileChooserWindow::HandleActivation(const runtime::Activation &activation)
{
    if (activation.event.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    const lumen::StructRow *row = ResolveBindingRow(session_, activation.event);
    if (const auto ev = session_.ResolveActionCall(activation.event.target_id, row, std::nullopt)) {
        DispatchTypedAction(*ev);
    }
}

void FileChooserWindow::HandleTextEdit(const runtime::TextEdit &edit)
{
    if (edit.event.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    const lumen::StructRow *row = ResolveBindingRow(session_, edit.event);
    if (const auto ev = session_.ResolveActionCall(edit.event.target_id, row, edit.text)) {
        DispatchTypedAction(*ev);
    }
}

bool FileChooserWindow::HandleKey(const contracts::KeyEvent &key)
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

void FileChooserWindow::DispatchTypedAction(const lumen::TypedActionEvent &event)
{
    switch (static_cast<FileChooserAction>(event.module_action_index)) {
    case FileChooserAction::SelectPlace:
        model_.SelectPlace(ArgInt64(event.args, 0));
        SyncModelToSession();
        break;
    case FileChooserAction::PinCurrentDir:
        if (model_.TogglePinCurrentDirectory()) {
            SyncModelToSession();
        }
        break;
    case FileChooserAction::UnpinPlace:
        if (model_.UnpinPlaceById(ArgInt64(event.args, 0))) {
            SyncModelToSession();
        }
        break;
    case FileChooserAction::SelectCrumb:
        model_.SelectCrumb(ArgInt64(event.args, 0));
        SyncModelToSession();
        break;
    case FileChooserAction::ClickEntry: {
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
    case FileChooserAction::EditSearch:
        model_.SetSearchQuery(ArgString(event.args, 0));
        SyncModelToSession();
        break;
    case FileChooserAction::EditSaveName:
        model_.SetSaveFilename(ArgString(event.args, 0));
        SyncModelToSession();
        break;
    case FileChooserAction::ToggleNewFolder:
        model_.ToggleNewFolderBar();
        SyncModelToSession();
        break;
    case FileChooserAction::CancelNewFolder:
        model_.CloseNewFolderBar();
        SyncModelToSession();
        break;
    case FileChooserAction::EditNewFolder:
        model_.SetNewFolderName(ArgString(event.args, 0));
        SyncModelToSession();
        break;
    case FileChooserAction::CreateNewFolder:
        model_.CreateNewFolder();
        SyncModelToSession();
        break;
    case FileChooserAction::OpenFilters:
        if (app_) {
            app_->TogglePopup("open_filters");
        }
        break;
    case FileChooserAction::SelectFilter:
        model_.SelectFilter(ArgInt64(event.args, 0));
        if (app_) {
            app_->ClosePopup();
        }
        SyncModelToSession();
        break;
    case FileChooserAction::Confirm:
        if (model_.CanConfirm()) {
            Finish(true);
        }
        break;
    case FileChooserAction::Cancel:
        Finish(false);
        break;
    }
}

} // namespace prism::portal
