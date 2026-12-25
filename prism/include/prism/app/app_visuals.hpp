#pragma once

#include "prism/protocols/apps.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace prism::app {

enum class AppAccentKind : std::uint8_t {
    Neutral = 0,
    Rose = 1,
    Cyan = 2,
    Ice = 3,
    Emerald = 4,
    Violet = 5,
};

inline std::uint8_t ResolveAppAccentKind(std::string_view accent) noexcept
{
    if (accent == "rose") {
        return static_cast<std::uint8_t>(AppAccentKind::Rose);
    }
    if (accent == "cyan") {
        return static_cast<std::uint8_t>(AppAccentKind::Cyan);
    }
    if (accent == "ice" || accent == "blue") {
        return static_cast<std::uint8_t>(AppAccentKind::Ice);
    }
    if (accent == "emerald" || accent == "green") {
        return static_cast<std::uint8_t>(AppAccentKind::Emerald);
    }
    if (accent == "violet" || accent == "purple") {
        return static_cast<std::uint8_t>(AppAccentKind::Violet);
    }
    return static_cast<std::uint8_t>(AppAccentKind::Neutral);
}

struct AppVisualInfo {
    std::string icon{"layers"};
    std::uint8_t accent_kind{0U};
};

class AppVisualResolver {
public:
    void SetInstalledApps(std::span<const proto::apps::InstalledApp> apps)
    {
        by_app_id_.clear();
        by_app_id_.reserve(apps.size());
        for (const auto &app : apps) {
            if (app.app_id.empty()) {
                continue;
            }
            AppVisualInfo info;
            info.icon = app.icon.empty() ? std::string("layers") : app.icon;
            info.accent_kind = ResolveAppAccentKind(app.accent);
            by_app_id_.insert_or_assign(app.app_id, std::move(info));
        }
    }

    AppVisualInfo Resolve(std::string_view app_id) const
    {
        if (app_id.empty()) {
            return {};
        }
        if (const auto it = by_app_id_.find(std::string(app_id)); it != by_app_id_.end()) {
            return it->second;
        }
        return {};
    }

private:
    std::unordered_map<std::string, AppVisualInfo> by_app_id_;
};

struct SlotIconSpec {
    double icon_size{0.0};
    bool visible{false};
};

inline SlotIconSpec ComputeSlotIconSpec(double slot_w, double slot_h, double ratio, double min_px,
                                        double max_px, double min_slot_side) noexcept
{
    const double limiting = std::min(slot_w, slot_h);
    if (!std::isfinite(limiting) || limiting < min_slot_side) {
        return {0.0, false};
    }
    const double scaled = std::floor(limiting * ratio);
    return {std::clamp(scaled, min_px, max_px), true};
}

} // namespace prism::app
