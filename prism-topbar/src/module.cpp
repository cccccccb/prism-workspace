#include "blueprint_model.hpp"
#include "lens_model.hpp"
#include "topbar_contract.hpp"
#include "topbar_gestures.hpp"
#include "wm_bridge.hpp"

#include "prism/app/backend_sdk.hpp"
#include "prism/app/module_adapter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::topbar {

namespace {

constexpr std::string_view kPopupAiLens = "open_ai_lens";
constexpr const char *kSysNetDir = "/sys/class/net";
constexpr const char *kSysPowerDir = "/sys/class/power_supply";
constexpr std::string_view kIconWifi = "wifi";
constexpr std::string_view kIconWifiOff = "wifi-off";
constexpr std::string_view kIconPower = "power";
constexpr std::string_view kIconBattery = "battery";

constexpr std::uint64_t kIdleTickNs = 1000000000ULL;
constexpr std::uint64_t kSysProbeIntervalNs = 5000000000ULL;
constexpr double kAuroraActiveOpacity = 0.28;

enum class QuickChipKind : std::uint8_t {
    AutoBsp = 0,
    MasterStack,
    FlipAxis,
    Screenshot,
};

struct QuickChipEntry {
    std::string_view token;
    QuickChipKind kind;
};

constexpr std::array<QuickChipEntry, 4> kQuickChips = {{
    {"auto_bsp", QuickChipKind::AutoBsp},
    {"master_stack", QuickChipKind::MasterStack},
    {"flip_axis", QuickChipKind::FlipAxis},
    {"screenshot", QuickChipKind::Screenshot},
}};

std::optional<QuickChipKind> ParseQuickChip(std::string_view token) noexcept
{
    for (const auto &entry : kQuickChips) {
        if (entry.token == token) {
            return entry.kind;
        }
    }
    return std::nullopt;
}

bool SupportsLayout(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, control_gesture) + sizeof(host->control_gesture) &&
           host->subscribe_layout && host->control_gesture;
}

bool SupportsPopupToggle(const PrismHostApiV1 *host) noexcept
{
    return host &&
           host->struct_size >=
               offsetof(PrismHostApiV1, toggle_popup) + sizeof(host->toggle_popup) &&
           host->toggle_popup;
}

std::string DetectNetworkIcon()
{
    std::error_code error;
    for (const auto &item : std::filesystem::directory_iterator(kSysNetDir, error)) {
        if (item.path().filename() == "lo") {
            continue;
        }

        std::string state;
        std::ifstream(item.path() / "operstate") >> state;
        if (state == "up") {
            return std::string(kIconWifi);
        }
    }
    return std::string(kIconWifiOff);
}

std::string DetectPowerIcon()
{
    std::error_code error;
    for (const auto &item : std::filesystem::directory_iterator(kSysPowerDir, error)) {
        std::string type;
        std::ifstream(item.path() / "type") >> type;
        if (type == "Battery") {
            return std::string(kIconBattery);
        }
    }
    return std::string(kIconPower);
}

} // namespace

class TopbarModule {
public:
    explicit TopbarModule(const PrismHostApiV1 *host)
        : host_(host), writer_(host), services_(host), system_(services_), apps_(services_),
          gestures_(host, wm_, blueprint_)
    {
        if (SupportsLayout(host_)) {
            subscription_ = host_->subscribe_layout(host_->context, 1);
        }

        RefreshInstalledApps();
        PublishLensResults();
        PublishInitialClock();
        ScheduleNextTick(1000000ULL);
    }

    void Tick(std::uint64_t now_ns)
    {
        UpdateStatus(now_ns);
    }

    void ThemeEvent(const PrismThemeEventV1 &event)
    {
        if (event.color_scheme.data && event.color_scheme.size > 0) {
            color_scheme_.assign(event.color_scheme.data, event.color_scheme.size);
        }
    }

    void OnServiceReply(const PrismServiceReplyV1 &reply)
    {
        services_.OnServiceReply(reply);
    }

    void OnServiceEvent(const PrismServiceEventV1 &event)
    {
        services_.OnServiceEvent(event);
    }

    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
    {
        switch (static_cast<LocalAction>(action_id)) {
        case LocalAction::ClearHover:
            HandleHoverTile(0);
            break;
        case LocalAction::HoverTile: {
            HoverTilePayload payload{};
            if (Contract::Decoder::DecodeHoverTile(args, payload)) {
                HandleHoverTile(static_cast<std::uint64_t>(std::max(0.0, payload.node_id)));
            }
            break;
        }
        case LocalAction::FocusTile: {
            FocusTilePayload payload{};
            if (Contract::Decoder::DecodeFocusTile(args, payload)) {
                HandleHoverTile(0);
                wm_.FocusNode(static_cast<std::uint64_t>(std::max(0.0, payload.node_id)));
            }
            break;
        }
        case LocalAction::FlipSeam: {
            FlipSeamPayload payload{};
            if (Contract::Decoder::DecodeFlipSeam(args, payload)) {
                wm_.FlipAxis(static_cast<std::uint64_t>(std::max(0.0, payload.parent_id)));
            }
            break;
        }
        case LocalAction::ApplyPreset: {
            ApplyPresetPayload payload{};
            if (Contract::Decoder::DecodeApplyPreset(args, payload)) {
                wm_.ApplyPreset(WmBridge::ParsePresetToken(payload.name));
            }
            break;
        }
        case LocalAction::EqualizeLayout:
            wm_.Equalize();
            break;
        case LocalAction::SwitchWorkspace: {
            SwitchWorkspacePayload payload{};
            if (Contract::Decoder::DecodeSwitchWorkspace(args, payload)) {
                const auto id = static_cast<std::uint64_t>(std::max(0.0, payload.ws_id));
                if (const auto name = blueprint_.WorkspaceNameById(id)) {
                    wm_.SwitchWorkspace(*name);
                }
            }
            break;
        }
        case LocalAction::AddWorkspace:
            wm_.SwitchWorkspace(blueprint_.NextWorkspaceName());
            break;
        case LocalAction::EditLensQuery: {
            EditLensQueryPayload payload{};
            if (Contract::Decoder::DecodeEditLensQuery(args, payload)) {
                lens_.SetQuery(payload.text);
                PublishLensResults();
            }
            break;
        }
        case LocalAction::RunQuickChip: {
            RunQuickChipPayload payload{};
            if (Contract::Decoder::DecodeRunQuickChip(args, payload)) {
                HandleQuickChip(payload.chip);
            }
            break;
        }
        case LocalAction::ActivateLensItem: {
            ActivateLensItemPayload payload{};
            if (Contract::Decoder::DecodeActivateLensItem(args, payload)) {
                HandleActivateLensItem(static_cast<std::int64_t>(payload.item_id));
            }
            break;
        }
        case LocalAction::OpenBlueprint:
        case LocalAction::OpenAiLens:
        case LocalAction::Count:
            break;
        }
    }

    void LayoutState(const PrismLayoutStateV1 &state)
    {
        const std::size_t min_size =
            offsetof(PrismLayoutStateV1, boundaries_size) + sizeof(state.boundaries_size);
        if (state.struct_size < min_size || state.subscription_id != subscription_) {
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

        gestures_.UpdateGroupTarget(state);
        HandleAiSnapshotFields(state);
        blueprint_.Rebuild(state);
        PublishBlueprint();
    }

    void Gesture(const PrismGestureEventV1 &event)
    {
        gestures_.HandleGesture(event, hovered_tile_id_);
    }

    void ControlResult(const PrismLayoutControlResultV1 &result)
    {
        gestures_.HandleControlResult(result);
    }

private:
    struct InstalledAppsCallback {
        TopbarModule *module{nullptr};

        void operator()(prism::app::ServiceResult<svc::AppsListInstalledReplyDto> result) const
        {
            if (module && result.Ok()) {
                module->lens_.SetInstalledApps(result.value.apps);
                module->PublishLensResults();
            }
        }
    };

    void RefreshInstalledApps()
    {
        if (!services_.Available()) {
            return;
        }
        apps_call_ = apps_.ListInstalled(InstalledAppsCallback{this});
    }

    void HandleHoverTile(std::uint64_t node_id)
    {
        if (node_id == hovered_tile_id_) {
            return;
        }
        hovered_tile_id_ = node_id;
        if (node_id != 0) {
            wm_.HighlightBlueprint(node_id, false);
        } else {
            wm_.ClearBlueprintHighlight(false);
        }
    }

    void HandleQuickChip(std::string_view chip_token)
    {
        const auto chip = ParseQuickChip(chip_token);
        if (!chip) {
            return;
        }

        std::string feedback;
        switch (*chip) {
        case QuickChipKind::AutoBsp:
            feedback = wm_.ApplyPreset(WmPreset::AutoBsp) ? "Applied Auto BSP" : "WM offline";
            break;
        case QuickChipKind::MasterStack:
            feedback = wm_.ApplyPreset(WmPreset::MasterStack) ? "Applied Master" : "WM offline";
            break;
        case QuickChipKind::FlipAxis:
            feedback = wm_.FlipAxis(0) ? "Flipped split axis" : "No split to flip";
            break;
        case QuickChipKind::Screenshot:
            feedback = wm_.CaptureScreenshot().summary;
            break;
        }

        const auto batch = writer_.Batch();
        writer_.SetLensFeedback(feedback);
    }

    void HandleActivateLensItem(std::int64_t item_id)
    {
        const auto item = lens_.FindResult(item_id);
        if (!item) {
            return;
        }

        std::string feedback;
        switch (item->kind) {
        case LensItemKind::LaunchApp:
            if (host_ && host_->launch_app && !item->payload.empty()) {
                host_->launch_app(host_->context, {item->payload.data(), item->payload.size()});
                feedback = "Launching " + item->title;
            }
            break;
        case LensItemKind::ApplyPreset:
            feedback = wm_.ApplyPreset(item->preset) ? ("Applied " + item->title) : "WM offline";
            break;
        case LensItemKind::Equalize:
            feedback = wm_.Equalize() ? "Equalized 50 : 50" : "WM offline";
            break;
        case LensItemKind::FlipAxis:
            feedback = wm_.FlipAxis(0) ? "Flipped split axis" : "No split to flip";
            break;
        case LensItemKind::Screenshot:
            feedback = wm_.CaptureScreenshot().summary;
            break;
        case LensItemKind::SwitchWorkspace:
            feedback =
                wm_.SwitchWorkspace(item->payload) ? ("Workspace " + item->payload) : "WM offline";
            break;
        case LensItemKind::SetColorScheme:
            if (host_ && host_->select_color_scheme) {
                const std::string_view next = (color_scheme_ == "light") ? "dark" : "light";
                host_->select_color_scheme(host_->context, {next.data(), next.size()});
                feedback = std::string("Theme: ") + std::string(next);
            }
            break;
        }

        lens_.SetQuery("");
        {
            const auto batch = writer_.Batch();
            writer_.SetLensQuery("");
            writer_.SetLensFeedback(feedback);
        }
        PublishLensResults();
    }

    void HandleAiSnapshotFields(const PrismLayoutStateV1 &state)
    {
        const std::size_t ai_min = offsetof(PrismLayoutStateV1, ai_activity_label_size) +
                                   sizeof(state.ai_activity_label_size);
        if (state.struct_size < ai_min) {
            return;
        }

        if (state.ai_lens_toggle_seq > last_ai_lens_seq_) {
            const bool had_baseline = ai_lens_seq_initialized_;
            last_ai_lens_seq_ = state.ai_lens_toggle_seq;
            ai_lens_seq_initialized_ = true;
            if (had_baseline && SupportsPopupToggle(host_)) {
                host_->toggle_popup(host_->context, {kPopupAiLens.data(), kPopupAiLens.size()});
            }
        } else if (!ai_lens_seq_initialized_) {
            last_ai_lens_seq_ = state.ai_lens_toggle_seq;
            ai_lens_seq_initialized_ = true;
        }

        ai_active_ = (state.ai_active != 0);
        if (ai_active_ && state.ai_activity_label && state.ai_activity_label_size > 0) {
            const std::string_view label(state.ai_activity_label, state.ai_activity_label_size);
            ai_status_text_ = "Prism AI · " + std::string(label);
        } else {
            ai_status_text_ = ai_active_ ? "Prism AI · Active" : "Prism AI · Ready";
        }
    }

    void PublishBlueprint()
    {
        tile_buf_.clear();
        tile_buf_.reserve(blueprint_.Tiles().size());
        for (const auto &tile : blueprint_.Tiles()) {
            tile_buf_.push_back({static_cast<double>(tile.node_id), tile.pos_x, tile.pos_y,
                                 tile.tile_w, tile.tile_h, tile.label, tile.icon_name, tile.focused,
                                 tile.ai_targeted});
        }

        seam_buf_.clear();
        seam_buf_.reserve(blueprint_.Seams().size());
        for (const auto &seam : blueprint_.Seams()) {
            seam_buf_.push_back({static_cast<double>(seam.seam_id),
                                 static_cast<double>(seam.parent_id), seam.pos_x, seam.pos_y,
                                 seam.seam_w, seam.seam_h, seam.vertical_line});
        }

        ws_buf_.clear();
        ws_buf_.reserve(blueprint_.Workspaces().size());
        for (const auto &ws : blueprint_.Workspaces()) {
            ws_buf_.push_back({static_cast<double>(ws.ws_id), ws.name, ws.active});
        }

        const auto batch = writer_.Batch();
        writer_.SetGroupImmersiveOpacity(
            gestures_.GroupMode() == PRISM_LAYOUT_GROUP_IMMERSIVE_V1 ? 1.0 : 0.0);
        writer_.SetAiActive(ai_active_);
        writer_.SetAiStatusText(ai_status_text_);
        writer_.SetAuroraPulseOpacity(ai_active_ ? kAuroraActiveOpacity : 0.0);
        writer_.SetActivePreset(WmBridge::PresetToken(blueprint_.ActivePreset()));
        writer_.SetBlueprintSummary(blueprint_.SummaryText());
        writer_.SetHasTiles(!tile_buf_.empty());
        writer_.SetBlueprintTiles(tile_buf_);
        writer_.SetBlueprintSeams(seam_buf_);
        writer_.SetWorkspaces(ws_buf_);
        writer_.SetWsBarWidth(static_cast<double>(ws_buf_.size() * 35U + 36U));
    }

    void PublishLensResults()
    {
        lens_buf_.clear();
        lens_buf_.reserve(lens_.Results().size());
        for (const auto &entry : lens_.Results()) {
            lens_buf_.push_back(
                {static_cast<double>(entry.item_id), entry.title, entry.category, entry.icon_name});
        }

        const auto batch = writer_.Batch();
        writer_.SetLensQuery(lens_.Query());
        writer_.SetHasLensQuery(!lens_.Query().empty());
        writer_.SetLensResults(lens_buf_);
    }

    void ScheduleNextTick(std::uint64_t delay_ns) const noexcept
    {
        if (host_ && host_->schedule_tick) {
            host_->schedule_tick(host_->context, delay_ns);
        }
    }

    void PublishInitialClock()
    {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        ::localtime_r(&now, &local);
        char clock_buf[64]{};
        std::strftime(clock_buf, sizeof(clock_buf), "%b %d  %H:%M", &local);
        last_clock_ = clock_buf;
        last_network_icon_ = cached_network_icon_;
        last_power_icon_ = cached_power_icon_;
        const auto batch = writer_.Batch();
        writer_.SetClockTime(last_clock_);
        writer_.SetNetworkIcon(last_network_icon_);
        writer_.SetPowerIcon(last_power_icon_);
        writer_.SetAuroraPulseOpacity(0.0);
    }

    void UpdateStatus(std::uint64_t now_ns)
    {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        ::localtime_r(&now, &local);
        char clock_buf[64]{};
        std::strftime(clock_buf, sizeof(clock_buf), "%b %d  %H:%M", &local);
        const std::string clock_text(clock_buf);

        if (last_sys_probe_ns_ == 0 || now_ns >= last_sys_probe_ns_ + kSysProbeIntervalNs) {
            last_sys_probe_ns_ = now_ns ? now_ns : 1;
            cached_network_icon_ = DetectNetworkIcon();
            cached_power_icon_ = DetectPowerIcon();
        }

        const bool changed = clock_text != last_clock_ ||
                             cached_network_icon_ != last_network_icon_ ||
                             cached_power_icon_ != last_power_icon_;
        if (changed) {
            last_clock_ = clock_text;
            last_network_icon_ = cached_network_icon_;
            last_power_icon_ = cached_power_icon_;
            const auto batch = writer_.Batch();
            writer_.SetClockTime(clock_text);
            writer_.SetNetworkIcon(cached_network_icon_);
            writer_.SetPowerIcon(cached_power_icon_);
        }

        ScheduleNextTick(kIdleTickNs);
    }

    const PrismHostApiV1 *host_{nullptr};
    Contract::Writer writer_;
    prism::app::ServiceClient services_;
    prism::app::SystemClient system_;
    prism::app::AppsClient apps_;
    prism::app::CallGuard apps_call_;
    WmBridge wm_;
    BlueprintModel blueprint_;
    LensModel lens_;
    TopbarGestureController gestures_;

    std::uint64_t subscription_{0};
    std::uint64_t hovered_tile_id_{0};
    std::uint64_t last_ai_lens_seq_{0};
    bool ai_lens_seq_initialized_{false};
    bool ai_active_{false};
    std::string ai_status_text_{"Prism AI · Ready"};
    std::string color_scheme_{"dark"};
    std::uint64_t last_sys_probe_ns_{0};
    std::string cached_network_icon_{kIconWifi};
    std::string cached_power_icon_{kIconPower};
    std::string last_clock_;
    std::string last_network_icon_;
    std::string last_power_icon_;

    std::vector<BlueprintTile> tile_buf_;
    std::vector<BlueprintSeam> seam_buf_;
    std::vector<WorkspaceTab> ws_buf_;
    std::vector<LensResultItem> lens_buf_;
};

} // namespace prism::topbar

PRISM_REGISTER_MODULE(prism::topbar::TopbarModule, prism::topbar::Contract)
