#include "prism/ipc/wm_messages.hpp"
#include "wlr_server_internal.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numbers>
#include <optional>
#include <string_view>

namespace prism::wm {
namespace {

constexpr std::uint64_t kDefaultAiHighlightTtlMs = 1800;
constexpr std::uint64_t kMaxHighlightTtlMs = 15000;
constexpr float kDefaultRimPhaseSpeedRadPerSec = 2.4f;
constexpr float kDefaultRimAttackPerSec = 8.5f;
constexpr float kDefaultRimDecayPerSec = 5.5f;
constexpr float kRimDecayFactor = 0.65f;
constexpr float kMinFadeDurationSec = 0.016f;
constexpr float kRimEpsilon = 0.001f;

enum class HighlightAction : std::uint8_t { ClearAll, ClearSource, SetTarget };

struct HighlightSourceEntry {
    std::string_view token;
    WlrServer::HighlightSource source;
};

constexpr std::array<HighlightSourceEntry, 5> kSourceTokens = {{
    {"blueprint", WlrServer::HighlightSource::BlueprintHover},
    {"hover", WlrServer::HighlightSource::BlueprintHover},
    {"drag", WlrServer::HighlightSource::BlueprintDrag},
    {"ai", WlrServer::HighlightSource::AiTarget},
    {"mcp", WlrServer::HighlightSource::AiTarget},
}};

constexpr std::array<std::string_view, 2> kClearTokens = {"clear", "off"};
constexpr std::string_view kClearAllToken = "all";
constexpr std::string_view kPulseToken = "pulse";

struct ParsedHighlightCommand {
    HighlightAction action{HighlightAction::ClearAll};
    WlrServer::HighlightSource source{WlrServer::HighlightSource::AiTarget};
    std::string_view selector;
    std::uint64_t ttl_ms{0};
    std::string activity_label;
    bool pulse_only{false};
    std::string error;
};

std::string FormatActivityLabel(std::string_view raw)
{
    if (raw.empty()) {
        return {};
    }
    std::string normalized(raw.substr(0, 64));
    for (char &ch : normalized) {
        if (ch == '_') {
            ch = ' ';
        }
    }
    return contracts::LayoutDisplayName(normalized);
}

bool ParseU64(std::string_view text, std::uint64_t &out) noexcept
{
    if (text.empty()) {
        return false;
    }
    std::uint64_t value = 0;
    const auto res = std::from_chars(text.data(), text.data() + text.size(), value);
    if (res.ec != std::errc{} || res.ptr != text.data() + text.size()) {
        return false;
    }
    out = value;
    return true;
}

bool IsClearToken(std::string_view token) noexcept
{
    for (const auto candidate : kClearTokens) {
        if (token == candidate) {
            return true;
        }
    }
    return false;
}

std::optional<WlrServer::HighlightSource> ParseHighlightSource(std::string_view text) noexcept
{
    for (const auto &entry : kSourceTokens) {
        if (entry.token == text) {
            return entry.source;
        }
    }
    return std::nullopt;
}

ParsedHighlightCommand ParseHighlightCommand(const std::vector<std::string> &args)
{
    ParsedHighlightCommand parsed;
    if (args.empty()) {
        parsed.action = HighlightAction::ClearAll;
        return parsed;
    }

    if (IsClearToken(args[0])) {
        if (args.size() < 2 || args[1] == kClearAllToken) {
            parsed.action = HighlightAction::ClearAll;
            return parsed;
        }
        const auto src = ParseHighlightSource(args[1]);
        if (!src) {
            parsed.error = "Unknown highlight source '" + args[1] + "'";
            return parsed;
        }
        parsed.action = HighlightAction::ClearSource;
        parsed.source = *src;
        return parsed;
    }

    std::size_t idx = 0;
    if (const auto src = ParseHighlightSource(args[0])) {
        parsed.source = *src;
        idx = 1;
    }

    if (idx >= args.size() || IsClearToken(args[idx])) {
        parsed.action = HighlightAction::ClearSource;
        return parsed;
    }

    parsed.action = HighlightAction::SetTarget;
    parsed.selector = args[idx];
    parsed.pulse_only =
        (parsed.source == WlrServer::HighlightSource::AiTarget && parsed.selector == kPulseToken);
    if (idx + 1 < args.size()) {
        if (!ParseU64(args[idx + 1], parsed.ttl_ms)) {
            parsed.error = "Invalid highlight ttl_ms";
            return parsed;
        }
    }
    if (idx + 2 < args.size()) {
        std::string combined = args[idx + 2];
        for (std::size_t k = idx + 3; k < args.size(); ++k) {
            combined.push_back(' ');
            combined += args[k];
        }
        parsed.activity_label = FormatActivityLabel(combined);
    }
    return parsed;
}

bool MatchesHighlightedWindow(const WlrXdgView &view,
                              const std::array<const Window *, 3> &targets) noexcept
{
    if (!view.managed || !view.mapped || !view.visible || view.fullscreen) {
        return false;
    }
    const Window *raw = view.managed.get();
    for (const Window *target : targets) {
        if (target && target == raw) {
            return true;
        }
    }
    return false;
}

std::string HighlightReplyJson(ipc::CommandReply reply)
{
    return nlohmann::json(reply).dump();
}

std::string HighlightErrorJson(std::string message)
{
    ipc::CommandReply reply;
    reply.status = "error";
    reply.message = std::move(message);
    return HighlightReplyJson(std::move(reply));
}

} // namespace

WlrServer::HighlightSlot &WlrServer::HighlightSlotFor(HighlightSource source) noexcept
{
    const auto index = static_cast<std::size_t>(source);
    return highlight_slots_[index < highlight_slots_.size() ? index : 0];
}

std::array<const Window *, 3> WlrServer::ResolveHighlightedWindows() const noexcept
{
    std::array<const Window *, 3> targets{};
    if (!compositor_) {
        return targets;
    }
    const auto &engine = compositor_->GetTreeEngine();
    for (std::size_t i = 0; i < highlight_slots_.size(); ++i) {
        if (highlight_slots_[i].node_id != 0) {
            targets[i] = engine.FindWindowByNodeId(highlight_slots_[i].node_id);
        }
    }
    return targets;
}

WlrServer::HighlightMotionParams WlrServer::ResolveHighlightMotion() const noexcept
{
    HighlightMotionParams params{kDefaultRimAttackPerSec, kDefaultRimDecayPerSec,
                                 kDefaultRimPhaseSpeedRadPerSec, false};
    if (!theme_snapshot_) {
        return params;
    }
    const auto &motion = theme_snapshot_->motion;
    if (contracts::IsReducedMotion(motion)) {
        return {0.0f, 0.0f, 0.0f, true};
    }

    params.phase_speed = static_cast<float>(std::clamp(motion.highlight_phase_speed, 0.0, 20.0));
    const contracts::MotionTransition *spec = contracts::FindMotion(motion, "highlight.fade");
    if (!spec) {
        spec = contracts::FindMotion(motion, "control.feedback");
    }
    if (!spec) {
        spec = contracts::FindMotion(motion, "panel.visibility");
    }
    if (!spec) {
        return params;
    }

    if (contracts::IsInstantTransition(*spec)) {
        params.instant = true;
        return params;
    }

    const double ms = spec->kind == contracts::MotionKind::Spring
                          ? spec->response_ms
                          : static_cast<double>(spec->duration_ms);
    const float duration_sec = std::max(kMinFadeDurationSec, static_cast<float>(ms / 1000.0));
    params.attack_rate = 1.0f / duration_sec;
    params.decay_rate = kRimDecayFactor / duration_sec;
    return params;
}

bool WlrServer::StepViewHighlight(WlrXdgView &view, const std::array<const Window *, 3> &targets,
                                  const HighlightMotionParams &params, float dt,
                                  bool &any_active) const noexcept
{
    const bool targeted = MatchesHighlightedWindow(view, targets);
    const float prev_intensity = view.prism_rim_intensity;
    const float prev_phase = view.prism_rim_phase;

    if (params.instant) {
        view.prism_rim_intensity = targeted ? 1.0f : 0.0f;
    } else if (targeted) {
        view.prism_rim_intensity = std::min(1.0f, prev_intensity + dt * params.attack_rate);
    } else {
        view.prism_rim_intensity = std::max(0.0f, prev_intensity - dt * params.decay_rate);
    }

    if (view.prism_rim_intensity > kRimEpsilon) {
        view.prism_rim_phase = highlight_phase_;
    } else {
        view.prism_rim_intensity = 0.0f;
    }

    const bool still_fading = (targeted && view.prism_rim_intensity < 1.0f - kRimEpsilon) ||
                              (!targeted && view.prism_rim_intensity > kRimEpsilon);
    const bool still_rotating = view.prism_rim_intensity > kRimEpsilon && params.phase_speed > 0.0f;
    if (still_fading || still_rotating) {
        any_active = true;
    }

    const bool intensity_changed = std::abs(view.prism_rim_intensity - prev_intensity) > 1e-4f;
    const bool phase_changed = view.prism_rim_intensity > kRimEpsilon &&
                               std::abs(view.prism_rim_phase - prev_phase) > 1e-4f;
    return intensity_changed || phase_changed;
}

void WlrServer::SetWindowHighlight(HighlightSource source, std::uint64_t node_id,
                                   std::uint64_t ttl_ms, std::string_view activity_label)
{
    const std::uint64_t now_ns = core::CurrentTimeNs();
    std::uint64_t effective_ttl_ms = ttl_ms;
    if (source == HighlightSource::AiTarget && effective_ttl_ms == 0) {
        effective_ttl_ms = kDefaultAiHighlightTtlMs;
    }
    effective_ttl_ms = std::min(effective_ttl_ms, kMaxHighlightTtlMs);

    if (source == HighlightSource::AiTarget && node_id == 0 && !activity_label.empty()) {
        ai_activity_label_ = FormatActivityLabel(activity_label);
        ai_activity_expires_ns_ =
            effective_ttl_ms > 0 ? (now_ns + effective_ttl_ms * 1000000ULL) : 0;
        InvalidateLayoutSnapshot();
        ScheduleFrames(FrameReason::Effects);
        return;
    }

    if (!node_id) {
        ClearWindowHighlight(source);
        return;
    }

    HighlightSlot &slot = HighlightSlotFor(source);
    slot.node_id = node_id;
    slot.expires_ns = effective_ttl_ms > 0 ? (now_ns + effective_ttl_ms * 1000000ULL) : 0;
    if (source == HighlightSource::AiTarget) {
        ai_activity_label_ = activity_label.empty() ? std::string("Operating Window")
                                                    : FormatActivityLabel(activity_label);
        ai_activity_expires_ns_ = slot.expires_ns;
        InvalidateLayoutSnapshot();
    }
    highlight_last_tick_ns_ = now_ns;
    InvalidateRimEffects();
    ScheduleFrames(FrameReason::Effects);
}

void WlrServer::ClearWindowHighlight(HighlightSource source)
{
    HighlightSlot &slot = HighlightSlotFor(source);
    const bool had_ai_activity = source == HighlightSource::AiTarget &&
                                 (ai_activity_expires_ns_ != 0 || !ai_activity_label_.empty());
    if (slot.node_id == 0 && slot.expires_ns == 0 && !had_ai_activity) {
        return;
    }

    slot = {};
    if (source == HighlightSource::AiTarget) {
        ai_activity_expires_ns_ = 0;
        ai_activity_label_.clear();
        InvalidateLayoutSnapshot();
    }
    InvalidateRimEffects();
    ScheduleFrames(FrameReason::Effects);
}

void WlrServer::ClearAllWindowHighlights()
{
    bool had_any = ai_activity_expires_ns_ != 0 || !ai_activity_label_.empty();
    for (auto &slot : highlight_slots_) {
        if (slot.node_id != 0 || slot.expires_ns != 0) {
            had_any = true;
            slot = {};
        }
    }
    if (had_any) {
        ai_activity_expires_ns_ = 0;
        ai_activity_label_.clear();
        InvalidateLayoutSnapshot();
        InvalidateRimEffects();
        ScheduleFrames(FrameReason::Effects);
    }
}

bool WlrServer::AdvanceWindowHighlights(std::uint64_t now_ns)
{
    bool has_target = false;
    bool has_expiring_timer = false;
    bool ai_expired = false;
    for (std::size_t i = 0; i < highlight_slots_.size(); ++i) {
        auto &slot = highlight_slots_[i];
        if (slot.expires_ns && now_ns >= slot.expires_ns) {
            slot = {};
            if (i == static_cast<std::size_t>(HighlightSource::AiTarget)) {
                ai_expired = true;
            }
        }
        has_target |= (slot.node_id != 0);
        has_expiring_timer |= (slot.expires_ns != 0);
    }

    if (ai_activity_expires_ns_ && now_ns >= ai_activity_expires_ns_) {
        ai_activity_expires_ns_ = 0;
        ai_activity_label_.clear();
        ai_expired = true;
    }
    has_expiring_timer |= (ai_activity_expires_ns_ != 0);
    if (ai_expired) {
        InvalidateLayoutSnapshot();
    }

    bool any_visible_rim = false;
    for (const auto &view : xdg_views_) {
        if (view && !view->shell_role && !view->dialog && view->prism_rim_intensity > kRimEpsilon) {
            any_visible_rim = true;
            break;
        }
    }

    if (!has_target && !any_visible_rim) {
        highlight_last_tick_ns_ = 0;
        return has_expiring_timer;
    }

    float dt = 1.0f / 60.0f;
    if (highlight_last_tick_ns_ > 0 && now_ns > highlight_last_tick_ns_) {
        dt = std::clamp(static_cast<float>(now_ns - highlight_last_tick_ns_) / 1e9f, 0.001f, 0.05f);
    }
    highlight_last_tick_ns_ = now_ns;

    const HighlightMotionParams params = ResolveHighlightMotion();
    if (params.phase_speed > 0.0f) {
        constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
        highlight_phase_ = std::fmod(highlight_phase_ + dt * params.phase_speed, kTwoPi);
    }

    bool any_changed = false;
    bool any_active = has_expiring_timer;
    const auto targets = ResolveHighlightedWindows();

    for (auto &view : xdg_views_) {
        if (!view || view->shell_role || view->dialog) {
            continue;
        }
        any_changed |= StepViewHighlight(*view, targets, params, dt, any_active);
    }

    if (any_changed) {
        InvalidateRimEffects();
    }
    if (!any_active) {
        highlight_last_tick_ns_ = 0;
    }
    return any_active;
}

std::string WlrServer::IpcHighlight(const std::string &, const std::vector<std::string> &args)
{
    if (!compositor_) {
        return HighlightErrorJson("Compositor unavailable");
    }

    const ParsedHighlightCommand cmd = ParseHighlightCommand(args);
    if (!cmd.error.empty()) {
        return HighlightErrorJson(cmd.error);
    }

    if (cmd.action == HighlightAction::ClearAll) {
        ClearAllWindowHighlights();
        ipc::CommandReply reply;
        reply.status = "ok";
        return HighlightReplyJson(std::move(reply));
    }

    if (cmd.action == HighlightAction::ClearSource) {
        ClearWindowHighlight(cmd.source);
        ipc::CommandReply reply;
        reply.status = "ok";
        return HighlightReplyJson(std::move(reply));
    }

    if (cmd.pulse_only) {
        const std::string_view label =
            cmd.activity_label.empty() ? std::string_view("AI Active") : cmd.activity_label;
        SetWindowHighlight(HighlightSource::AiTarget, 0, cmd.ttl_ms, label);
        ipc::CommandReply reply;
        reply.status = "ok";
        return HighlightReplyJson(std::move(reply));
    }

    std::string err;
    WlrXdgView *target = ResolveTargetXdgView(cmd.selector, err);
    if (!target || !target->managed) {
        return HighlightErrorJson(err.empty() ? "Highlight target not found" : err);
    }

    const auto node = compositor_->GetTreeEngine().FindViewForWindow(target->managed);
    if (!node) {
        return HighlightErrorJson("Target window has no tree node");
    }

    SetWindowHighlight(cmd.source, node->GetNodeId(), cmd.ttl_ms, cmd.activity_label);
    ipc::CommandReply reply;
    reply.status = "ok";
    reply.node_id = node->GetNodeId();
    reply.instance_id = target->managed->GetInstance();
    reply.app = target->managed->GetAppId();
    return HighlightReplyJson(std::move(reply));
}

} // namespace prism::wm
