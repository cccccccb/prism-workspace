#include "prism/contracts/motion.hpp"
#include <cmath>
#include <set>
#include <stdexcept>

namespace prism::contracts {
namespace {
bool InRange(double value, double low, double high)
{
    return std::isfinite(value) && value >= low && value <= high;
}

bool ValidPose(const MotionPose2D &pose)
{
    return InRange(pose.translate_x, -512, 512) && InRange(pose.translate_y, -512, 512) &&
           InRange(pose.scale, 0.5, 1.5) && InRange(pose.origin_x, 0, 1) &&
           InRange(pose.origin_y, 0, 1) && InRange(pose.opacity, 0, 1);
}
} // namespace

void ValidateTaskMotionGeometry(const TaskMotionGeometry &value)
{
    if (!ValidPose(value.panel_hidden) || !ValidPose(value.owner_open) ||
        value.panel_hidden.opacity != 0) {
        throw std::invalid_argument("Invalid task motion geometry");
    }
    if (value.panel_projection && (!InRange(value.panel_projection->rotate_x_degrees, -45, 45) ||
                                   !InRange(value.panel_projection->distance, 256, 8192))) {
        throw std::invalid_argument("Invalid task panel projection");
    }
}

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

void ValidateMotion(const MotionSet &set)
{
    if (!ValidMotionName(set.id) || set.id.find('.') != std::string::npos ||
        set.transitions.empty() || set.transitions.size() > 64) {
        throw std::invalid_argument("Invalid MotionSet identity or capacity");
    }
    std::set<std::string> names;
    for (const auto &entry : set.transitions) {
        if (!ValidMotionName(entry.name) || !names.insert(entry.name).second ||
            entry.duration_ms > 10000 || static_cast<unsigned>(entry.easing) > 3) {
            throw std::invalid_argument("Invalid or duplicate motion transition");
        }
    }
    if (set.task_geometry) {
        ValidateTaskMotionGeometry(*set.task_geometry);
    }
}

const MotionTransition *FindMotion(const MotionSet &set, std::string_view name) noexcept
{
    for (const auto &entry : set.transitions) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}
} // namespace prism::contracts
