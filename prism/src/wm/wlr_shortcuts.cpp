#include "wlr_shortcuts.hpp"

#include "prism/contracts/shortcut_keys.hpp"
#include "prism/core/logging.hpp"

#include <cerrno>
#include <cstring>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>
#include <wayland-server-core.h>
#include <wlr/types/wlr_keyboard.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace prism::wm {

namespace {

constexpr std::uint32_t kModShift = contracts::kShortcutModShift;
constexpr std::uint32_t kModCtrl = contracts::kShortcutModCtrl;
constexpr std::uint32_t kModAlt = contracts::kShortcutModAlt;
constexpr std::uint32_t kModSuper = contracts::kShortcutModSuper;
constexpr int kReconnectIntervalMs = 500;

constexpr std::uint32_t kAsciiUpperA = 0x0041U;
constexpr std::uint32_t kAsciiUpperZ = 0x005AU;
constexpr std::uint32_t kAsciiCaseDelta = 0x0020U;

std::uint32_t NormalizeKeysym(std::uint32_t keysym) noexcept
{
    if (keysym >= kAsciiUpperA && keysym <= kAsciiUpperZ) {
        return keysym + kAsciiCaseDelta;
    }
    return keysym;
}

std::uint32_t TranslateWlrModifiers(std::uint32_t wlr_mods) noexcept
{
    std::uint32_t mask = 0U;
    if ((wlr_mods & WLR_MODIFIER_SHIFT) != 0U) {
        mask |= kModShift;
    }
    if ((wlr_mods & WLR_MODIFIER_CTRL) != 0U) {
        mask |= kModCtrl;
    }
    if ((wlr_mods & WLR_MODIFIER_ALT) != 0U) {
        mask |= kModAlt;
    }
    if ((wlr_mods & WLR_MODIFIER_LOGO) != 0U) {
        mask |= kModSuper;
    }
    return mask;
}

proto::shortcuts::ShortcutSpec MakeWmSpec(std::string id, std::string title, std::string category,
                                          std::uint32_t modifiers, std::uint32_t keysym,
                                          proto::shortcuts::ShortcutContext context,
                                          proto::shortcuts::WmActionKind action,
                                          std::int32_t arg = 0)
{
    proto::shortcuts::ShortcutSpec spec{};
    spec.shortcut_id = std::move(id);
    spec.title = std::move(title);
    spec.category = std::move(category);
    spec.default_combo.modifiers = modifiers;
    spec.default_combo.keysym = NormalizeKeysym(keysym);
    spec.default_combo.trigger = proto::shortcuts::TriggerMode::OnPress;
    spec.default_combo.context = context;
    spec.scope = proto::shortcuts::ShortcutScope::SystemShell;
    spec.route_kind = proto::shortcuts::RouteKind::CompositorLocal;
    spec.wm_action = action;
    spec.wm_arg = arg;
    return spec;
}

std::vector<proto::shortcuts::ShortcutSpec> BuildBuiltinWmSpecs()
{
    using Ctx = proto::shortcuts::ShortcutContext;
    using Act = proto::shortcuts::WmActionKind;

    std::vector<proto::shortcuts::ShortcutSpec> specs;
    specs.reserve(48U);

    // Focus navigation
    specs.push_back(MakeWmSpec("wm.focus.left", "Focus Left", "Windows", kModSuper, XKB_KEY_Left,
                               Ctx::Global, Act::FocusLeft));
    specs.push_back(MakeWmSpec("wm.focus.left.vi", "Focus Left (H)", "Windows", kModSuper,
                               XKB_KEY_h, Ctx::Global, Act::FocusLeft));
    specs.push_back(MakeWmSpec("wm.focus.right", "Focus Right", "Windows", kModSuper, XKB_KEY_Right,
                               Ctx::Global, Act::FocusRight));
    specs.push_back(MakeWmSpec("wm.focus.right.vi", "Focus Right (L)", "Windows", kModSuper,
                               XKB_KEY_l, Ctx::Global, Act::FocusRight));
    specs.push_back(MakeWmSpec("wm.focus.up", "Focus Up", "Windows", kModSuper, XKB_KEY_Up,
                               Ctx::Global, Act::FocusUp));
    specs.push_back(MakeWmSpec("wm.focus.up.vi", "Focus Up (K)", "Windows", kModSuper, XKB_KEY_k,
                               Ctx::Global, Act::FocusUp));
    specs.push_back(MakeWmSpec("wm.focus.down", "Focus Down", "Windows", kModSuper, XKB_KEY_Down,
                               Ctx::Global, Act::FocusDown));
    specs.push_back(MakeWmSpec("wm.focus.down.vi", "Focus Down (J)", "Windows", kModSuper,
                               XKB_KEY_j, Ctx::Global, Act::FocusDown));

    // Swap tiled windows
    const std::uint32_t kSuperShift = kModSuper | kModShift;
    specs.push_back(MakeWmSpec("wm.swap.left", "Swap Left", "Windows", kSuperShift, XKB_KEY_Left,
                               Ctx::Global, Act::SwapLeft));
    specs.push_back(MakeWmSpec("wm.swap.left.vi", "Swap Left (H)", "Windows", kSuperShift,
                               XKB_KEY_h, Ctx::Global, Act::SwapLeft));
    specs.push_back(MakeWmSpec("wm.swap.right", "Swap Right", "Windows", kSuperShift, XKB_KEY_Right,
                               Ctx::Global, Act::SwapRight));
    specs.push_back(MakeWmSpec("wm.swap.right.vi", "Swap Right (L)", "Windows", kSuperShift,
                               XKB_KEY_l, Ctx::Global, Act::SwapRight));
    specs.push_back(MakeWmSpec("wm.swap.up", "Swap Up", "Windows", kSuperShift, XKB_KEY_Up,
                               Ctx::Global, Act::SwapUp));
    specs.push_back(MakeWmSpec("wm.swap.up.vi", "Swap Up (K)", "Windows", kSuperShift, XKB_KEY_k,
                               Ctx::Global, Act::SwapUp));
    specs.push_back(MakeWmSpec("wm.swap.down", "Swap Down", "Windows", kSuperShift, XKB_KEY_Down,
                               Ctx::Global, Act::SwapDown));
    specs.push_back(MakeWmSpec("wm.swap.down.vi", "Swap Down (J)", "Windows", kSuperShift,
                               XKB_KEY_j, Ctx::Global, Act::SwapDown));

    // Tiling & Window lifecycle
    specs.push_back(MakeWmSpec("wm.layout.splitv", "Split Vertical", "Layout", kModSuper, XKB_KEY_v,
                               Ctx::Global, Act::LayoutSplitV));
    specs.push_back(MakeWmSpec("wm.layout.splith", "Split Horizontal", "Layout", kModSuper,
                               XKB_KEY_b, Ctx::Global, Act::LayoutSplitH));
    specs.push_back(MakeWmSpec("wm.window.fullscreen", "Toggle Fullscreen", "Windows", kModSuper,
                               XKB_KEY_f, Ctx::Global, Act::ToggleFullscreen));
    specs.push_back(MakeWmSpec("wm.group.restore", "Restore Desktop Group", "Layout", kSuperShift,
                               XKB_KEY_f, Ctx::Global, Act::RestoreDesktopGroup));
    specs.push_back(MakeWmSpec("wm.window.close", "Close Focused Window", "Windows", kSuperShift,
                               XKB_KEY_q, Ctx::Global, Act::CloseFocused));

    // Workspaces & Zoom Overview (Global)
    const std::uint32_t kSuperCtrl = kModSuper | kModCtrl;
    specs.push_back(MakeWmSpec("wm.overview.toggle", "Toggle Workspaces Overview", "Workspaces",
                               kModSuper, XKB_KEY_Tab, Ctx::Global, Act::ToggleOverview));
    specs.push_back(MakeWmSpec("wm.workspace.prev", "Previous Workspace", "Workspaces", kSuperCtrl,
                               XKB_KEY_Left, Ctx::Global, Act::SwitchWorkspacePrev));
    specs.push_back(MakeWmSpec("wm.workspace.prev.vi", "Previous Workspace (H)", "Workspaces",
                               kSuperCtrl, XKB_KEY_h, Ctx::Global, Act::SwitchWorkspacePrev));
    specs.push_back(MakeWmSpec("wm.workspace.next", "Next Workspace", "Workspaces", kSuperCtrl,
                               XKB_KEY_Right, Ctx::Global, Act::SwitchWorkspaceNext));
    specs.push_back(MakeWmSpec("wm.workspace.next.vi", "Next Workspace (L)", "Workspaces",
                               kSuperCtrl, XKB_KEY_l, Ctx::Global, Act::SwitchWorkspaceNext));

    for (std::int32_t idx = 1; idx <= 9; ++idx) {
        const std::uint32_t key = XKB_KEY_1 + static_cast<std::uint32_t>(idx - 1);
        const std::string num = std::to_string(idx);
        specs.push_back(MakeWmSpec("wm.workspace.switch." + num, "Workspace " + num, "Workspaces",
                                   kModSuper, key, Ctx::Global, Act::SwitchWorkspaceIndex, idx));
        specs.push_back(MakeWmSpec("wm.workspace.move." + num, "Move Window to Workspace " + num,
                                   "Workspaces", kSuperShift, key, Ctx::Global,
                                   Act::MoveWindowWorkspaceIndex, idx));
    }

    // Workspaces Zoom Overview contextual navigation
    specs.push_back(MakeWmSpec("wm.overview.exit.esc", "Exit Overview (Esc)", "Overview", 0U,
                               XKB_KEY_Escape, Ctx::Overview, Act::ExitOverview));
    specs.push_back(MakeWmSpec("wm.overview.exit.enter", "Exit Overview (Enter)", "Overview", 0U,
                               XKB_KEY_Return, Ctx::Overview, Act::ExitOverview));
    specs.push_back(MakeWmSpec("wm.overview.exit.kp_enter", "Exit Overview (KP Enter)", "Overview",
                               0U, XKB_KEY_KP_Enter, Ctx::Overview, Act::ExitOverview));
    specs.push_back(MakeWmSpec("wm.overview.prev", "Overview Previous Workspace", "Overview", 0U,
                               XKB_KEY_Left, Ctx::Overview, Act::SwitchWorkspacePrev));
    specs.push_back(MakeWmSpec("wm.overview.prev.vi", "Overview Previous Workspace (H)", "Overview",
                               0U, XKB_KEY_h, Ctx::Overview, Act::SwitchWorkspacePrev));
    specs.push_back(MakeWmSpec("wm.overview.next", "Overview Next Workspace", "Overview", 0U,
                               XKB_KEY_Right, Ctx::Overview, Act::SwitchWorkspaceNext));
    specs.push_back(MakeWmSpec("wm.overview.next.vi", "Overview Next Workspace (L)", "Overview", 0U,
                               XKB_KEY_l, Ctx::Overview, Act::SwitchWorkspaceNext));
    specs.push_back(MakeWmSpec("wm.overview.new", "Overview New Workspace (N)", "Overview", 0U,
                               XKB_KEY_n, Ctx::Overview, Act::CreateWorkspace));
    specs.push_back(MakeWmSpec("wm.overview.new.eq", "Overview New Workspace (=)", "Overview", 0U,
                               XKB_KEY_equal, Ctx::Overview, Act::CreateWorkspace));
    specs.push_back(MakeWmSpec("wm.overview.new.plus", "Overview New Workspace (+)", "Overview",
                               kModShift, XKB_KEY_equal, Ctx::Overview, Act::CreateWorkspace));
    specs.push_back(MakeWmSpec("wm.overview.new.kp_add", "Overview New Workspace (KP +)",
                               "Overview", 0U, XKB_KEY_KP_Add, Ctx::Overview,
                               Act::CreateWorkspace));
    return specs;
}

} // namespace

std::size_t WlrShortcuts::LookupKeyHash::operator()(const LookupKey &k) const noexcept
{
    std::uint64_t h = static_cast<std::uint64_t>(k.keysym);
    h ^= (static_cast<std::uint64_t>(k.modifiers) << 32U);
    h ^= (static_cast<std::uint64_t>(k.context) << 40U);
    h ^= (static_cast<std::uint64_t>(k.trigger) << 48U);
    h ^= (h >> 33U);
    h *= 0xff51afd7ed558ccdULL;
    h ^= (h >> 33U);
    return static_cast<std::size_t>(h);
}

WlrShortcuts::~WlrShortcuts()
{
    Shutdown();
}

void WlrShortcuts::Initialize(wl_event_loop *loop)
{
    loop_ = loop;
    LoadBuiltinFallback();
    if (!loop_) {
        return;
    }
    TryConnect();
}

void WlrShortcuts::Shutdown()
{
    if (reconnect_timer_) {
        wl_event_source_remove(reconnect_timer_);
        reconnect_timer_ = nullptr;
    }
    if (fd_source_) {
        wl_event_source_remove(fd_source_);
        fd_source_ = nullptr;
    }
    conn_.reset();
    loop_ = nullptr;
}

void WlrShortcuts::LoadBuiltinFallback()
{
    table_.clear();
    const auto specs = BuildBuiltinWmSpecs();
    table_.reserve(specs.size());
    std::uint64_t synthetic_id = 1U;
    for (const auto &spec : specs) {
        const LookupKey key{static_cast<std::uint8_t>(spec.default_combo.context),
                            static_cast<std::uint8_t>(spec.default_combo.trigger),
                            spec.default_combo.modifiers, spec.default_combo.keysym};
        table_[key] = {synthetic_id++, spec.route_kind, spec.wm_action, spec.wm_arg};
    }
}

void WlrShortcuts::ApplyTable(const proto::shortcuts::CompiledTableSnapshot &snapshot)
{
    table_revision_ = snapshot.revision;
    table_.clear();
    table_.reserve(snapshot.bindings.size());
    for (const auto &b : snapshot.bindings) {
        const LookupKey key{static_cast<std::uint8_t>(b.combo.context),
                            static_cast<std::uint8_t>(b.combo.trigger), b.combo.modifiers,
                            NormalizeKeysym(b.combo.keysym)};
        table_[key] = {b.binding_id, b.route_kind, b.wm_action, b.wm_arg};
    }
}

std::optional<MatchedShortcut>
WlrShortcuts::Match(proto::shortcuts::ShortcutContext context, std::uint32_t wlr_modifiers,
                    std::uint32_t keysym, proto::shortcuts::TriggerMode trigger) const noexcept
{
    const std::uint32_t mods = TranslateWlrModifiers(wlr_modifiers);
    const std::uint32_t norm = NormalizeKeysym(keysym);
    const LookupKey direct{static_cast<std::uint8_t>(context), static_cast<std::uint8_t>(trigger),
                           mods, norm};
    if (const auto it = table_.find(direct); it != table_.end()) {
        return it->second;
    }
    if (context == proto::shortcuts::ShortcutContext::Overview) {
        const LookupKey global{static_cast<std::uint8_t>(proto::shortcuts::ShortcutContext::Global),
                               static_cast<std::uint8_t>(trigger), mods, norm};
        if (const auto it = table_.find(global); it != table_.end()) {
            return it->second;
        }
    }
    return std::nullopt;
}

void WlrShortcuts::ReportTriggered(std::uint64_t binding_id, std::uint32_t serial,
                                   std::uint64_t timestamp_ns)
{
    if (!conn_ || conn_->Closed() || binding_id == 0U) {
        return;
    }
    proto::shortcuts::ReportTriggered req{};
    req.binding_id = binding_id;
    req.serial = serial;
    req.timestamp_ns = timestamp_ns;

    prism::svc::Frame frame{};
    frame.header.msg_type = static_cast<std::uint8_t>(prism::svc::MsgType::Call);
    frame.header.flags = static_cast<std::uint8_t>(prism::svc::FrameFlags::JsonDto);
    frame.header.req_id = next_req_id_++;
    frame.header.service_id = static_cast<std::uint32_t>(proto::shortcuts::kServiceId);
    frame.header.method_id = static_cast<std::uint32_t>(proto::shortcuts::Method::ReportTriggered);
    frame.payload = proto::EncodeDto(req);
    SendFrame(frame);
}

void WlrShortcuts::TryConnect()
{
    if (!loop_ || conn_) {
        return;
    }

    const std::string path = prism::svc::ResolveDefaultSocketPath().string();
    sockaddr_un addr{};
    if (path.empty() || path.size() >= sizeof(addr.sun_path)) {
        ScheduleReconnect();
        return;
    }

    prism::svc::ScopedFd sock(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (!sock) {
        ScheduleReconnect();
        return;
    }

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1U);
    if (::connect(sock.Get(), reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0 &&
        errno != EINPROGRESS) {
        ScheduleReconnect();
        return;
    }

    const int raw_fd = sock.Get();
    conn_ = std::make_unique<prism::svc::UdsConnection>(std::move(sock));
    fd_source_ = wl_event_loop_add_fd(
        loop_, raw_fd, WL_EVENT_READABLE | WL_EVENT_HANGUP | WL_EVENT_ERROR, OnFdEvent, this);
    if (!fd_source_) {
        conn_.reset();
        ScheduleReconnect();
        return;
    }

    PRISM_LOG_INFO("WLR-SHORTCUTS", "Connected to prismd shortcut registry at '%s'", path.c_str());
    SendInitialRegistration();
}

void WlrShortcuts::SendInitialRegistration()
{
    if (!conn_ || conn_->Closed()) {
        return;
    }

    // 1. Subscribe to WatchTable so prismd pushes compiled tables on any change.
    table_sub_id_ = next_req_id_++;
    prism::svc::Frame sub{};
    sub.header.msg_type = static_cast<std::uint8_t>(prism::svc::MsgType::Subscribe);
    sub.header.flags = static_cast<std::uint8_t>(prism::svc::FrameFlags::JsonDto);
    sub.header.req_id = table_sub_id_;
    sub.header.service_id = static_cast<std::uint32_t>(proto::shortcuts::kServiceId);
    sub.header.method_id = static_cast<std::uint32_t>(proto::shortcuts::Topic::TableEvents);
    SendFrame(sub);

    // 2. Register all builtin WM shortcuts under prism.wm; daemon compiles & pushes table.
    proto::shortcuts::Register reg{};
    reg.items = BuildBuiltinWmSpecs();
    prism::svc::Frame call{};
    call.header.msg_type = static_cast<std::uint8_t>(prism::svc::MsgType::Call);
    call.header.flags = static_cast<std::uint8_t>(prism::svc::FrameFlags::JsonDto);
    call.header.req_id = next_req_id_++;
    call.header.service_id = static_cast<std::uint32_t>(proto::shortcuts::kServiceId);
    call.header.method_id = static_cast<std::uint32_t>(proto::shortcuts::Method::Register);
    call.payload = proto::EncodeDto(reg);
    SendFrame(call);
}

void WlrShortcuts::SendFrame(const prism::svc::Frame &frame)
{
    if (!conn_ || conn_->Closed()) {
        return;
    }
    if (!conn_->QueueFrame(frame) || !conn_->FlushWrites()) {
        HandleDisconnect();
        return;
    }
    UpdateFdInterest();
}

void WlrShortcuts::UpdateFdInterest()
{
    if (!fd_source_ || !conn_) {
        return;
    }
    std::uint32_t mask = WL_EVENT_READABLE | WL_EVENT_HANGUP | WL_EVENT_ERROR;
    if (conn_->HasPendingWrite()) {
        mask |= WL_EVENT_WRITABLE;
    }
    wl_event_source_fd_update(fd_source_, mask);
}

void WlrShortcuts::HandleIncomingFrame(const prism::svc::Frame &frame)
{
    const auto msg_type = static_cast<prism::svc::MsgType>(frame.header.msg_type);
    const auto svc_id = static_cast<prism::svc::ServiceId>(frame.header.service_id);
    if (svc_id != proto::shortcuts::kServiceId) {
        return;
    }

    if (msg_type == prism::svc::MsgType::Event &&
        frame.header.method_id ==
            static_cast<std::uint32_t>(proto::shortcuts::Topic::TableEvents)) {
        proto::shortcuts::CompiledTableSnapshot snapshot{};
        if (proto::DecodeDto(frame.payload, snapshot)) {
            ApplyTable(snapshot);
            PRISM_LOG_INFO("WLR-SHORTCUTS", "Applied compiled shortcut table rev=%llu (%zu active)",
                           static_cast<unsigned long long>(snapshot.revision),
                           snapshot.bindings.size());
        }
        return;
    }

    if (msg_type == prism::svc::MsgType::Reply &&
        frame.header.method_id ==
            static_cast<std::uint32_t>(proto::shortcuts::Method::GetCompiledTable) &&
        frame.header.status_code == static_cast<std::uint32_t>(prism::svc::Status::Ok)) {
        proto::shortcuts::CompiledTableSnapshot snapshot{};
        if (proto::DecodeDto(frame.payload, snapshot)) {
            ApplyTable(snapshot);
        }
    }
}

void WlrShortcuts::HandleDisconnect()
{
    if (fd_source_) {
        wl_event_source_remove(fd_source_);
        fd_source_ = nullptr;
    }
    conn_.reset();
    LoadBuiltinFallback();
    ScheduleReconnect();
}

void WlrShortcuts::ScheduleReconnect()
{
    if (!loop_) {
        return;
    }
    if (!reconnect_timer_) {
        reconnect_timer_ = wl_event_loop_add_timer(loop_, OnReconnectTimer, this);
    }
    if (reconnect_timer_) {
        wl_event_source_timer_update(reconnect_timer_, kReconnectIntervalMs);
    }
}

int WlrShortcuts::OnFdEvent(int, std::uint32_t mask, void *data)
{
    auto *self = static_cast<WlrShortcuts *>(data);
    if (!self || !self->conn_) {
        return 0;
    }

    if ((mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR)) != 0U) {
        self->HandleDisconnect();
        return 0;
    }

    if ((mask & WL_EVENT_WRITABLE) != 0U) {
        if (!self->conn_->FlushWrites()) {
            self->HandleDisconnect();
            return 0;
        }
    }

    if ((mask & WL_EVENT_READABLE) != 0U) {
        std::vector<prism::svc::Frame> frames;
        if (!self->conn_->ReadAvailable(frames)) {
            self->HandleDisconnect();
            return 0;
        }
        for (const auto &frame : frames) {
            self->HandleIncomingFrame(frame);
        }
    }

    self->UpdateFdInterest();
    return 0;
}

int WlrShortcuts::OnReconnectTimer(void *data)
{
    auto *self = static_cast<WlrShortcuts *>(data);
    if (self && !self->conn_) {
        self->TryConnect();
    }
    return 0;
}

} // namespace prism::wm
