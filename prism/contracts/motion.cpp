#include "prism/contracts/motion.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <stdexcept>

namespace prism::contracts {
namespace {

bool InRange(double value, double low, double high) noexcept
{
    return std::isfinite(value) && value >= low && value <= high;
}

bool ValidBezier(const CubicBezier &bezier) noexcept
{
    return InRange(bezier.x1, 0.0, 1.0) && InRange(bezier.x2, 0.0, 1.0) &&
           InRange(bezier.y1, -4.0, 4.0) && InRange(bezier.y2, -4.0, 4.0);
}

bool ValidPose(const MotionPose2D &pose) noexcept
{
    return InRange(pose.translate_x, -512.0, 512.0) && InRange(pose.translate_y, -512.0, 512.0) &&
           InRange(pose.scale, 0.5, 1.5) && InRange(pose.origin_x, 0.0, 1.0) &&
           InRange(pose.origin_y, 0.0, 1.0) && InRange(pose.opacity, 0.0, 1.0);
}

std::string_view Trim(std::string_view text) noexcept
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    return text;
}

bool ParseDoubleExact(std::string_view text, double &out) noexcept
{
    text = Trim(text);
    if (text.empty()) {
        return false;
    }
    double value = 0.0;
    const auto res = std::from_chars(text.data(), text.data() + text.size(), value);
    if (res.ec != std::errc{} || res.ptr != text.data() + text.size() || !std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

void ValidateTransition(const MotionTransition &entry)
{
    if (!ValidMotionName(entry.name) || entry.delay_ms > 5000) {
        throw std::invalid_argument("Invalid motion transition identity or delay");
    }
    if (entry.kind == MotionKind::Duration) {
        if (entry.duration_ms > 10000 || static_cast<unsigned>(entry.easing) > 4) {
            throw std::invalid_argument("Invalid duration motion transition");
        }
        if (entry.easing == MotionEasing::CubicBezier && !ValidBezier(entry.bezier)) {
            throw std::invalid_argument("Invalid cubic-bezier control points");
        }
        return;
    }
    if (entry.kind == MotionKind::Spring) {
        if (!InRange(entry.response_ms, 10.0, 5000.0) || !InRange(entry.damping_ratio, 0.1, 10.0) ||
            entry.max_duration_ms < 50 || entry.max_duration_ms > 15000) {
            throw std::invalid_argument("Invalid spring motion transition");
        }
        return;
    }
    throw std::invalid_argument("Unknown motion transition kind");
}

} // namespace

bool ValidMotionName(std::string_view name) noexcept
{
    if (name.empty() || name.size() > 64) {
        return false;
    }
    for (const auto c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-' || c == '.')) {
            return false;
        }
    }
    return true;
}

std::optional<ParsedEasing> ParseEasingSpec(std::string_view text) noexcept
{
    text = Trim(text);
    if (text == "linear") {
        return ParsedEasing{MotionEasing::Linear, {}};
    }
    if (text == "easeInCubic") {
        return ParsedEasing{MotionEasing::EaseInCubic, {}};
    }
    if (text == "easeOutCubic") {
        return ParsedEasing{MotionEasing::EaseOutCubic, {}};
    }
    if (text == "easeInOutCubic") {
        return ParsedEasing{MotionEasing::EaseInOutCubic, {}};
    }

    constexpr std::string_view kPrefix = "cubic-bezier(";
    if (!text.starts_with(kPrefix) || !text.ends_with(')')) {
        return std::nullopt;
    }
    std::string_view inner = text.substr(kPrefix.size(), text.size() - kPrefix.size() - 1);
    std::array<double, 4> values{};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto comma = inner.find(',');
        if ((i < 3 && comma == std::string_view::npos) ||
            (i == 3 && comma != std::string_view::npos)) {
            return std::nullopt;
        }
        const auto part = i < 3 ? inner.substr(0, comma) : inner;
        if (!ParseDoubleExact(part, values[i])) {
            return std::nullopt;
        }
        if (i < 3) {
            inner.remove_prefix(comma + 1);
        }
    }

    const CubicBezier bezier{values[0], values[1], values[2], values[3]};
    if (!ValidBezier(bezier)) {
        return std::nullopt;
    }
    return ParsedEasing{MotionEasing::CubicBezier, bezier};
}

bool IsInstantTransition(const MotionTransition &transition) noexcept
{
    return transition.kind == MotionKind::Duration && transition.duration_ms == 0 &&
           transition.delay_ms == 0;
}

bool IsReducedMotion(const MotionSet &set) noexcept
{
    if (set.reduced_motion) {
        return true;
    }
    return !set.transitions.empty() &&
           std::all_of(set.transitions.begin(), set.transitions.end(), IsInstantTransition);
}

void SortMotionSet(MotionSet &set)
{
    std::sort(set.transitions.begin(), set.transitions.end(),
              [](const MotionTransition &a, const MotionTransition &b) { return a.name < b.name; });
    std::sort(
        set.choreographies.begin(), set.choreographies.end(),
        [](const MotionChoreography &a, const MotionChoreography &b) { return a.name < b.name; });
}

void ValidateMotionChoreography(const MotionChoreography &value)
{
    if (!ValidMotionName(value.name) || !ValidPose(value.enter_pose) ||
        !ValidPose(value.background_pose)) {
        throw std::invalid_argument("Invalid motion choreography");
    }
    if (value.projection && (!InRange(value.projection->rotate_x_degrees, -45.0, 45.0) ||
                             !InRange(value.projection->distance, 256.0, 8192.0))) {
        throw std::invalid_argument("Invalid motion choreography projection");
    }
}

void ValidateMotion(const MotionSet &set)
{
    if (!ValidMotionName(set.id) || set.id.find('.') != std::string::npos ||
        set.transitions.empty() || set.transitions.size() > kMaxMotionTransitions ||
        set.choreographies.size() > kMaxMotionChoreographies ||
        !InRange(set.highlight_phase_speed, 0.0, 12.0) ||
        (set.reduced_motion && set.highlight_phase_speed != 0.0)) {
        throw std::invalid_argument("Invalid MotionSet identity or capacity");
    }

    for (std::size_t i = 0; i < set.transitions.size(); ++i) {
        ValidateTransition(set.transitions[i]);
        if (i > 0 && !(set.transitions[i - 1].name < set.transitions[i].name)) {
            throw std::invalid_argument("Duplicate or unsorted motion transitions");
        }
    }

    for (std::size_t i = 0; i < set.choreographies.size(); ++i) {
        ValidateMotionChoreography(set.choreographies[i]);
        if (i > 0 && !(set.choreographies[i - 1].name < set.choreographies[i].name)) {
            throw std::invalid_argument("Duplicate or unsorted motion choreographies");
        }
    }
}

const MotionTransition *FindMotion(const MotionSet &set, std::string_view name) noexcept
{
    const auto it = std::lower_bound(
        set.transitions.begin(), set.transitions.end(), name,
        [](const MotionTransition &entry, std::string_view key) { return entry.name < key; });
    if (it != set.transitions.end() && it->name == name) {
        return &(*it);
    }
    return nullptr;
}

const MotionChoreography *FindChoreography(const MotionSet &set, std::string_view name) noexcept
{
    const auto it = std::lower_bound(
        set.choreographies.begin(), set.choreographies.end(), name,
        [](const MotionChoreography &entry, std::string_view key) { return entry.name < key; });
    if (it != set.choreographies.end() && it->name == name) {
        return &(*it);
    }
    return nullptr;
}

} // namespace prism::contracts
