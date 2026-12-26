#pragma once

#include "desktop_contract.hpp"

#include "prism/app/app_visuals.hpp"
#include "prism/contracts/app_control.h"
#include "prism/protocols/apps.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace prism::desktop {

struct OwnedSnapOption {
    std::string key;
    double slot_id{0.0};
    bool is_minimized{false};
    double node_id{0.0};
    std::string app_id;
    std::string title;
    std::string icon;

    bool operator==(const OwnedSnapOption &) const noexcept = default;
};

struct OwnedSnapSlot {
    double slot_id{0.0};
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};
    std::vector<OwnedSnapOption> owned_options;
    mutable std::vector<SnapAssistOption> options_view;

    bool operator==(const OwnedSnapSlot &other) const noexcept
    {
        return slot_id == other.slot_id && x == other.x && y == other.y && w == other.w &&
               h == other.h && owned_options == other.owned_options;
    }

    SnapAssistSlot AsView() const
    {
        options_view.clear();
        options_view.reserve(owned_options.size());
        for (const auto &opt : owned_options) {
            SnapAssistOption view{};
            view.key = opt.key;
            view.slot_id = opt.slot_id;
            view.is_minimized = opt.is_minimized;
            view.node_id = opt.node_id;
            view.app_id = opt.app_id;
            view.title = opt.title;
            view.icon = opt.icon;
            options_view.push_back(view);
        }
        SnapAssistSlot out{};
        out.slot_id = slot_id;
        out.x = x;
        out.y = y;
        out.w = w;
        out.h = h;
        out.options = options_view;
        return out;
    }
};

class SnapAssistModel {
public:
    void SetInstalledApps(std::span<const proto::apps::InstalledApp> apps);
    bool Update(const PrismLayoutStateV1 &state, const prism::app::AppVisualResolver &visuals);
    bool RefreshInstalledOptions(const prism::app::AppVisualResolver &visuals);

    const std::vector<OwnedSnapSlot> &Slots() const noexcept
    {
        return slots_;
    }

private:
    struct LaunchableApp {
        std::string app_id;
        std::string name;
        std::string icon;
    };

    struct CachedMinimized {
        std::uint64_t node_id{0U};
        std::string app_id;
        std::string title;
    };

    struct CachedSlotRect {
        std::uint32_t slot_id{0U};
        double x{0.0};
        double y{0.0};
        double w{0.0};
        double h{0.0};
    };

    bool RebuildSlots(const prism::app::AppVisualResolver &visuals);

    std::vector<LaunchableApp> launchable_apps_;
    std::vector<CachedSlotRect> raw_slots_;
    std::vector<CachedMinimized> raw_minimized_;
    bool overview_active_{false};
    std::vector<OwnedSnapSlot> slots_;
};

} // namespace prism::desktop
