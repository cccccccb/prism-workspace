#include "notify_windows.hpp"

#include "prism/runtime/blueprint.hpp"
#include "prism/runtime/scene.hpp"

#include <algorithm>
#include <iostream>
#include <utility>

namespace prism::portal {

namespace {

constexpr int kNotifyShadowPad = 24;
constexpr int kDesktopCardWidth = 360;
constexpr int kDesktopStackWidth = kDesktopCardWidth + 2 * kNotifyShadowPad;
constexpr int kDesktopStackHeight = 568;
constexpr std::int64_t kProgressRefreshMs = 100;

enum class DesktopNotifyAction : std::uint32_t {
    Dismiss = 0,
    InvokeAction0 = 1,
    InvokeAction1 = 2,
    HoverEnter = 3,
    HoverLeave = 4,
};

enum class ToastSlot : std::uint32_t {
    Tone = 0,
    IconName = 1,
    Title = 2,
    Message = 3,
    HasMessage = 4,
    HasAct0 = 5,
    Act0Label = 6,
    Act0Primary = 7,
    Act0Width = 8,
    HasAct1 = 9,
    Act1Label = 10,
    Act1Primary = 11,
    Act1Width = 12,
};

enum class ToastAction : std::uint32_t {
    Dismiss = 0,
    InvokeAction0 = 1,
    InvokeAction1 = 2,
    HoverEnter = 3,
    HoverLeave = 4,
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

std::uint64_t ArgUint64(const std::vector<lumen::RuntimeValue> &args, std::size_t index) noexcept
{
    if (index >= args.size()) {
        return 0U;
    }
    if (const auto *num = std::get_if<double>(&args[index]); num && *num > 0.0) {
        return static_cast<std::uint64_t>(*num);
    }
    return 0U;
}

void MergeDelta(lumen::BatchDelta &pending, const lumen::BatchDelta &delta, bool &ui_dirty)
{
    if (delta.dirty_slots.empty() && !delta.structure_changed) {
        return;
    }
    ui_dirty = true;
    pending.impact = pending.impact | delta.impact;
    pending.structure_changed = pending.structure_changed || delta.structure_changed;
    for (const std::uint32_t slot : delta.dirty_slots) {
        if (std::find(pending.dirty_slots.begin(), pending.dirty_slots.end(), slot) ==
            pending.dirty_slots.end()) {
            pending.dirty_slots.push_back(slot);
        }
    }
}

lumen::ListValue BuildDesktopNotifyList(const std::vector<NotifyEntry> &items)
{
    lumen::ListValue list;
    list.rows.reserve(items.size());
    for (const auto &item : items) {
        const bool has_act0 = !item.actions.empty();
        const bool has_act1 = item.actions.size() >= 2U;
        lumen::StructRow row;
        row.key = static_cast<std::int64_t>(item.id);
        row.fields = {
            static_cast<double>(item.id),
            static_cast<double>(item.tone),
            item.icon_name,
            item.title,
            item.message,
            !item.message.empty(),
            !item.actions.empty(),
            has_act0,
            has_act0 ? item.actions[0].label : std::string{},
            has_act0 ? item.actions[0].is_primary : false,
            has_act0 ? item.actions[0].width : 64.0,
            has_act1,
            has_act1 ? item.actions[1].label : std::string{},
            has_act1 ? item.actions[1].is_primary : false,
            has_act1 ? item.actions[1].width : 64.0,
            item.timeout_ms > 0U,
            ComputeProgressWidth(item, static_cast<double>(kDesktopCardWidth)),
            item.header_height,
            item.card_height,
        };
        list.rows.push_back(std::move(row));
    }
    return list;
}

} // namespace

NotifyDesktopWindow::NotifyDesktopWindow(std::shared_ptr<const ir::CompiledPackageIR> ir,
                                         NotifyReportCallback on_report)
    : ir_(std::move(ir)), on_report_(std::move(on_report))
{
}

NotifyDesktopWindow::~NotifyDesktopWindow()
{
    CloseAll();
}

void NotifyDesktopWindow::BindLumenSchema()
{
    if (schema_bound_) {
        return;
    }
    session_.RegisterModuleSchema(
        {
            {"items", ir::ValueType::List, "DesktopNotifyRow"},
        },
        {
            {"dismiss", 1},
            {"invoke_action0", 1},
            {"invoke_action1", 1},
            {"hover_enter", 1},
            {"hover_leave", 1},
        });
    schema_bound_ = true;
}

bool NotifyDesktopWindow::OpenWindow(const PortalWindowConfig &config)
{
    if (opened_ || !ir_) {
        return opened_;
    }

    BindLumenSchema();
    const auto bound = session_.InstallIR(ir_);
    if (!bound.ok) {
        std::cerr << "prism-portal: notify_desktop InstallIR failed: " << bound.diagnostic << "\n";
        return false;
    }

    SyncQueueToSession();

    sdk::ClientConfig cfg{};
    cfg.socket = config.wayland_display;
    cfg.app_id = "prism.notify.desktop";
    cfg.title = "Notifications";
    cfg.font_path = config.font_path;
    cfg.width = kDesktopStackWidth;
    cfg.height = kDesktopStackHeight;
    cfg.dialog_mode = true;
    cfg.dialog_modal = false;

    app_ = std::make_unique<sdk::ClientApplication>(std::move(cfg));
    if (!app_->FrontendReady()) {
        app_.reset();
        return false;
    }

    std::string diag;
    if (!app_->ApplyTheme(config.theme, &diag)) {
        std::cerr << "prism-portal: notify_desktop ApplyTheme failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    app_->OnAction(std::bind_front(&NotifyDesktopWindow::HandleActivation, this));
    app_->OnHover(std::bind_front(&NotifyDesktopWindow::HandleHover, this));

    const auto load = app_->BeginUiLoad();
    if (!app_->OpenBlueprint(load, session_.BuildBlueprint(), &diag)) {
        std::cerr << "prism-portal: notify_desktop OpenBlueprint failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    ui_dirty_ = false;
    pending_delta_ = {};
    last_tick_ = std::chrono::steady_clock::now();
    opened_ = true;
    return true;
}

bool NotifyDesktopWindow::Push(NotifyEntry entry, const PortalWindowConfig &config)
{
    queue_.Push(std::move(entry));
    if (!opened_) {
        if (!OpenWindow(config)) {
            CloseAll();
            return false;
        }
        return true;
    }

    if (app_) {
        std::string diag;
        app_->ApplyTheme(config.theme, &diag);
    }
    SyncQueueToSession();
    FlushUi();
    return true;
}

void NotifyDesktopWindow::CloseById(std::uint64_t id)
{
    if (!queue_.Remove(id)) {
        return;
    }
    if (queue_.Empty()) {
        CloseAll();
        return;
    }
    SyncQueueToSession();
    FlushUi();
}

void NotifyDesktopWindow::CloseAll() noexcept
{
    if (app_) {
        app_->Close();
        app_.reset();
    }
    opened_ = false;
    ui_dirty_ = false;
    pending_delta_ = {};
}

void NotifyDesktopWindow::CollectWakeFds(std::vector<pollfd> &out) const
{
    if (opened_ && app_) {
        app_->CollectWakeFds(out);
    }
}

void NotifyDesktopWindow::Pump()
{
    if (!opened_ || !app_) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_tick_).count();
    last_tick_ = now;

    if (elapsed_ms > 0) {
        const auto expired = queue_.AdvanceTimers(elapsed_ms);
        for (const auto &report : expired) {
            if (on_report_) {
                on_report_(report);
            }
        }
        if (!expired.empty()) {
            if (queue_.Empty()) {
                CloseAll();
                return;
            }
            SyncQueueToSession();
        } else if (queue_.HasActiveTimers()) {
            progress_accum_ms_ += elapsed_ms;
            if (progress_accum_ms_ >= kProgressRefreshMs) {
                progress_accum_ms_ = 0;
                SyncQueueToSession();
            }
        }
    }

    const bool alive = app_->Pump(0);
    FlushUi();
    if (!alive || queue_.Empty()) {
        CloseAll();
    }
}

void NotifyDesktopWindow::SyncQueueToSession()
{
    session_.BeginStateBatch();
    session_.SetModuleList(0U, BuildDesktopNotifyList(queue_.Visible()));
    const auto delta = session_.CommitStateBatch();
    MergeDelta(pending_delta_, delta, ui_dirty_);
}

void NotifyDesktopWindow::FlushUi()
{
    if (!opened_ || !app_ || !ui_dirty_) {
        return;
    }

    const lumen::BatchDelta delta = std::move(pending_delta_);
    const bool rebuild = delta.structure_changed;
    pending_delta_ = {};
    ui_dirty_ = false;

    if (!rebuild) {
        if (const auto patches = session_.EvaluateScenePatches(delta);
            patches && app_->ApplyNodePatches(*patches)) {
            return;
        }
    }

    const auto load = app_->BeginUiLoad();
    app_->ReplaceBlueprint(load, session_.BuildBlueprint());
}

void NotifyDesktopWindow::HandleActivation(const runtime::Activation &activation)
{
    if (activation.event.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    const lumen::StructRow *row = ResolveBindingRow(session_, activation.event);
    if (const auto ev = session_.ResolveActionCall(activation.event.target_id, row, std::nullopt)) {
        DispatchTypedAction(*ev);
    }
}

void NotifyDesktopWindow::HandleHover(const runtime::EventBinding &binding)
{
    if (binding.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    const lumen::StructRow *row = ResolveBindingRow(session_, binding);
    if (const auto ev = session_.ResolveActionCall(binding.target_id, row, std::nullopt)) {
        DispatchTypedAction(*ev);
    }
}

void NotifyDesktopWindow::DispatchTypedAction(const lumen::TypedActionEvent &event)
{
    const std::uint64_t nid = ArgUint64(event.args, 0);
    if (nid == 0U) {
        return;
    }

    switch (static_cast<DesktopNotifyAction>(event.module_action_index)) {
    case DesktopNotifyAction::Dismiss:
        if (auto report = queue_.Dismiss(nid)) {
            if (on_report_) {
                on_report_(std::move(*report));
            }
            if (queue_.Empty()) {
                CloseAll();
            } else {
                SyncQueueToSession();
            }
        }
        return;
    case DesktopNotifyAction::InvokeAction0:
    case DesktopNotifyAction::InvokeAction1: {
        const std::size_t idx = static_cast<DesktopNotifyAction>(event.module_action_index) ==
                                        DesktopNotifyAction::InvokeAction1
                                    ? 1U
                                    : 0U;
        if (auto report = queue_.InvokeAction(nid, idx)) {
            const std::uint64_t done_id = report->notification_id;
            if (on_report_) {
                on_report_(std::move(*report));
                on_report_(
                    NotifyReport{done_id, "closed", {}, proto::notify::CloseReason::ActionInvoked});
            }
            if (queue_.Empty()) {
                CloseAll();
            } else {
                SyncQueueToSession();
            }
        }
        return;
    }
    case DesktopNotifyAction::HoverEnter:
        queue_.SetHovered(nid, true);
        return;
    case DesktopNotifyAction::HoverLeave:
        queue_.SetHovered(nid, false);
        return;
    }
}

NotifyToastWindow::NotifyToastWindow(NotifyEntry entry,
                                     std::shared_ptr<const ir::CompiledPackageIR> ir,
                                     const PortalWindowConfig &config,
                                     NotifyReportCallback on_report)
    : entry_(std::move(entry)), geom_(ComputeToastGeometry(entry_)), ir_(std::move(ir)),
      config_(config), on_report_(std::move(on_report))
{
}

NotifyToastWindow::~NotifyToastWindow()
{
    Close();
}

void NotifyToastWindow::BindLumenSchema()
{
    using VT = ir::ValueType;
    session_.RegisterModuleSchema(
        {
            {"tone", VT::Number, ""},
            {"icon_name", VT::String, ""},
            {"title", VT::String, ""},
            {"message", VT::String, ""},
            {"has_message", VT::Bool, ""},
            {"has_act0", VT::Bool, ""},
            {"act0_label", VT::String, ""},
            {"act0_primary", VT::Bool, ""},
            {"act0_width", VT::Number, ""},
            {"has_act1", VT::Bool, ""},
            {"act1_label", VT::String, ""},
            {"act1_primary", VT::Bool, ""},
            {"act1_width", VT::Number, ""},
        },
        {
            {"dismiss", 0},
            {"invoke_action0", 0},
            {"invoke_action1", 0},
            {"hover_enter", 0},
            {"hover_leave", 0},
        });
}

bool NotifyToastWindow::Open()
{
    if (opened_ || !ir_) {
        return false;
    }

    BindLumenSchema();
    const auto bound = session_.InstallIR(ir_);
    if (!bound.ok) {
        std::cerr << "prism-portal: notify_toast InstallIR failed: " << bound.diagnostic << "\n";
        return false;
    }

    SyncEntryToSession();

    sdk::ClientConfig cfg{};
    cfg.socket = config_.wayland_display;
    cfg.app_id = "prism.notify.toast";
    cfg.title = entry_.title;
    cfg.font_path = config_.font_path;
    cfg.width = geom_.width + 2 * kNotifyShadowPad;
    cfg.height = geom_.height + 2 * kNotifyShadowPad;
    cfg.dialog_mode = true;
    cfg.dialog_modal = false;
    cfg.foreign_parent_handle = entry_.parent_window;

    app_ = std::make_unique<sdk::ClientApplication>(std::move(cfg));
    if (!app_->FrontendReady()) {
        app_.reset();
        return false;
    }

    std::string diag;
    if (!app_->ApplyTheme(config_.theme, &diag)) {
        std::cerr << "prism-portal: notify_toast ApplyTheme failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    app_->OnAction(std::bind_front(&NotifyToastWindow::HandleActivation, this));
    app_->OnHover(std::bind_front(&NotifyToastWindow::HandleHover, this));

    const auto load = app_->BeginUiLoad();
    if (!app_->OpenBlueprint(load, session_.BuildBlueprint(), &diag)) {
        std::cerr << "prism-portal: notify_toast OpenBlueprint failed: " << diag << "\n";
        app_.reset();
        return false;
    }

    ui_dirty_ = false;
    pending_delta_ = {};
    last_tick_ = std::chrono::steady_clock::now();
    opened_ = true;
    return true;
}

void NotifyToastWindow::Close() noexcept
{
    if (app_) {
        app_->Close();
        app_.reset();
    }
    opened_ = false;
}

void NotifyToastWindow::CollectWakeFds(std::vector<pollfd> &out) const
{
    if (opened_ && !finished_ && app_) {
        app_->CollectWakeFds(out);
    }
}

bool NotifyToastWindow::Pump()
{
    if (finished_ || !app_) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_tick_).count();
    last_tick_ = now;

    if (elapsed_ms > 0 && entry_.timeout_ms > 0U && !entry_.hovered) {
        entry_.remaining_ms -= elapsed_ms;
        if (entry_.remaining_ms <= 0) {
            FinishClosed(proto::notify::CloseReason::Expired);
            return false;
        }
    }

    const bool alive = app_->Pump(0);
    FlushUi();
    if (!alive || app_->IsCloseRequested()) {
        FinishClosed(proto::notify::CloseReason::ParentClosed);
        return false;
    }
    return !finished_;
}

void NotifyToastWindow::SyncEntryToSession()
{
    auto set_s = [this](ToastSlot slot, lumen::RuntimeValue val) {
        session_.SetModuleScalar(static_cast<std::uint32_t>(slot), std::move(val));
    };

    const bool has_act0 = !entry_.actions.empty();
    const bool has_act1 = entry_.actions.size() >= 2U;

    session_.BeginStateBatch();
    set_s(ToastSlot::Tone, static_cast<double>(entry_.tone));
    set_s(ToastSlot::IconName, entry_.icon_name);
    set_s(ToastSlot::Title, entry_.title);
    set_s(ToastSlot::Message, entry_.message);
    set_s(ToastSlot::HasMessage, !entry_.message.empty());
    set_s(ToastSlot::HasAct0, has_act0);
    set_s(ToastSlot::Act0Label, has_act0 ? entry_.actions[0].label : std::string{});
    set_s(ToastSlot::Act0Primary, has_act0 ? entry_.actions[0].is_primary : false);
    set_s(ToastSlot::Act0Width, has_act0 ? entry_.actions[0].width : 64.0);
    set_s(ToastSlot::HasAct1, has_act1);
    set_s(ToastSlot::Act1Label, has_act1 ? entry_.actions[1].label : std::string{});
    set_s(ToastSlot::Act1Primary, has_act1 ? entry_.actions[1].is_primary : false);
    set_s(ToastSlot::Act1Width, has_act1 ? entry_.actions[1].width : 72.0);

    const auto delta = session_.CommitStateBatch();
    MergeDelta(pending_delta_, delta, ui_dirty_);
}

void NotifyToastWindow::FlushUi()
{
    if (!opened_ || !app_ || !ui_dirty_) {
        return;
    }

    const lumen::BatchDelta delta = std::move(pending_delta_);
    const bool rebuild = delta.structure_changed;
    pending_delta_ = {};
    ui_dirty_ = false;

    if (!rebuild) {
        if (const auto patches = session_.EvaluateScenePatches(delta);
            patches && app_->ApplyNodePatches(*patches)) {
            return;
        }
    }

    const auto load = app_->BeginUiLoad();
    app_->ReplaceBlueprint(load, session_.BuildBlueprint());
}

void NotifyToastWindow::FinishClosed(proto::notify::CloseReason reason)
{
    if (finished_) {
        return;
    }
    finished_ = true;
    if (on_report_) {
        on_report_(NotifyReport{entry_.id, "closed", {}, reason});
    }
}

void NotifyToastWindow::InvokeAction(std::size_t index)
{
    if (finished_ || index >= entry_.actions.size()) {
        return;
    }
    finished_ = true;
    if (on_report_) {
        on_report_(NotifyReport{entry_.id, "action", entry_.actions[index].id,
                                proto::notify::CloseReason::ActionInvoked});
        on_report_(
            NotifyReport{entry_.id, "closed", {}, proto::notify::CloseReason::ActionInvoked});
    }
}

void NotifyToastWindow::HandleActivation(const runtime::Activation &activation)
{
    if (activation.event.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    if (const auto ev =
            session_.ResolveActionCall(activation.event.target_id, nullptr, std::nullopt)) {
        DispatchTypedAction(*ev);
    }
}

void NotifyToastWindow::HandleHover(const runtime::EventBinding &binding)
{
    if (binding.kind != runtime::EventTargetKind::LumenActionCall) {
        return;
    }
    if (const auto ev = session_.ResolveActionCall(binding.target_id, nullptr, std::nullopt)) {
        DispatchTypedAction(*ev);
    }
}

void NotifyToastWindow::DispatchTypedAction(const lumen::TypedActionEvent &event)
{
    switch (static_cast<ToastAction>(event.module_action_index)) {
    case ToastAction::Dismiss:
        FinishClosed(proto::notify::CloseReason::Dismissed);
        return;
    case ToastAction::InvokeAction0:
        InvokeAction(0U);
        return;
    case ToastAction::InvokeAction1:
        InvokeAction(1U);
        return;
    case ToastAction::HoverEnter:
        entry_.hovered = true;
        return;
    case ToastAction::HoverLeave:
        entry_.hovered = false;
        return;
    }
}

} // namespace prism::portal
