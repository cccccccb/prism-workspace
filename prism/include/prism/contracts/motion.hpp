#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::contracts {

enum class MotionKind : std::uint8_t { Duration = 0, Spring = 1 };

enum class MotionEasing : std::uint8_t {
    Linear = 0,
    EaseInCubic = 1,
    EaseOutCubic = 2,
    EaseInOutCubic = 3,
    CubicBezier = 4
};

struct CubicBezier {
    double x1{0.0};
    double y1{0.0};
    double x2{1.0};
    double y2{1.0};
    bool operator==(const CubicBezier &) const = default;
};

struct ParsedEasing {
    MotionEasing easing{MotionEasing::Linear};
    CubicBezier bezier{};
    bool operator==(const ParsedEasing &) const = default;
};

struct MotionTransition {
    std::string name;
    MotionKind kind{MotionKind::Duration};
    std::uint32_t duration_ms{};
    std::uint32_t delay_ms{};
    MotionEasing easing{MotionEasing::Linear};
    CubicBezier bezier{};
    double response_ms{300.0};
    double damping_ratio{1.0};
    std::uint32_t max_duration_ms{3000};
    bool operator==(const MotionTransition &) const = default;
};

struct MotionPose2D {
    double translate_x{};
    double translate_y{};
    double scale{1.0};
    double origin_x{0.5};
    double origin_y{0.5};
    double opacity{1.0};
    bool operator==(const MotionPose2D &) const = default;
};

struct MotionProjection3D {
    double rotate_x_degrees{};
    double distance{900.0};
    bool operator==(const MotionProjection3D &) const = default;
};

struct MotionChoreography {
    std::string name;
    MotionPose2D enter_pose{0.0, 0.0, 1.0, 0.5, 1.0, 0.0};
    MotionPose2D background_pose{};
    std::optional<MotionProjection3D> projection{};
    bool operator==(const MotionChoreography &) const = default;
};

struct MotionSet {
    std::string id;
    bool reduced_motion{false};
    double highlight_phase_speed{2.4};
    std::vector<MotionTransition> transitions;
    std::vector<MotionChoreography> choreographies;
    bool operator==(const MotionSet &) const = default;
};

inline constexpr std::size_t kMaxMotionTransitions = 64;
inline constexpr std::size_t kMaxMotionChoreographies = 32;

bool ValidMotionName(std::string_view name) noexcept;
std::optional<ParsedEasing> ParseEasingSpec(std::string_view text) noexcept;
bool IsInstantTransition(const MotionTransition &transition) noexcept;
bool IsReducedMotion(const MotionSet &set) noexcept;
void SortMotionSet(MotionSet &set);
void ValidateMotionChoreography(const MotionChoreography &choreography);
void ValidateMotion(const MotionSet &set);
const MotionTransition *FindMotion(const MotionSet &set, std::string_view name) noexcept;
const MotionChoreography *FindChoreography(const MotionSet &set, std::string_view name) noexcept;

} // namespace prism::contracts
