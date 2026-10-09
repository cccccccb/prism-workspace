#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::contracts {
enum class MotionEasing : std::uint8_t { Linear, EaseInCubic, EaseOutCubic, EaseInOutCubic };

struct MotionTransition {
    std::string name;
    std::uint32_t duration_ms{};
    MotionEasing easing{MotionEasing::Linear};
    bool operator==(const MotionTransition &) const = default;
};

struct MotionPose2D {
    double translate_x{};
    double translate_y{};
    double scale{1};
    double origin_x{0.5};
    double origin_y{0.5};
    double opacity{1};
    bool operator==(const MotionPose2D &) const = default;
};

struct TaskMotionGeometry {
    MotionPose2D panel_hidden{0, 0, 1, 0.5, 1, 0};
    MotionPose2D owner_open;

    struct PanelProjection {
        double rotate_x_degrees{};
        double distance{900};
        bool operator==(const PanelProjection &) const = default;
    };

    std::optional<PanelProjection> panel_projection{};
    bool operator==(const TaskMotionGeometry &) const = default;
};

struct MotionSet {
    std::string id;
    std::vector<MotionTransition> transitions;
    std::optional<TaskMotionGeometry> task_geometry{};
    bool operator==(const MotionSet &) const = default;
};

bool ValidMotionName(std::string_view name) noexcept;
void ValidateTaskMotionGeometry(const TaskMotionGeometry &);
void ValidateMotion(const MotionSet &set);
const MotionTransition *FindMotion(const MotionSet &set, std::string_view name) noexcept;
} // namespace prism::contracts
