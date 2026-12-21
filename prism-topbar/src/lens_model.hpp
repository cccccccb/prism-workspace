#pragma once

#include "prism/protocols/apps.hpp"
#include "wm_bridge.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::topbar {

enum class LensItemKind : std::uint8_t {
    LaunchApp = 0,
    ApplyPreset,
    Equalize,
    FlipAxis,
    Screenshot,
    SwitchWorkspace,
    SetColorScheme,
};

struct LensResultEntry {
    std::int64_t item_id{0};
    LensItemKind kind{LensItemKind::LaunchApp};
    std::string title;
    std::string category;
    std::string icon_name;
    std::string payload;
    WmPreset preset{WmPreset::AutoBsp};
};

class LensModel {
public:
    LensModel();

    void SetInstalledApps(const std::vector<proto::apps::InstalledApp> &apps);
    void SetQuery(std::string_view query);

    const std::string &Query() const noexcept
    {
        return query_;
    }

    const std::vector<LensResultEntry> &Results() const noexcept
    {
        return results_;
    }

    std::optional<LensResultEntry> FindResult(std::int64_t item_id) const;

private:
    struct AppRecord {
        std::string app_id;
        std::string name;
        std::string icon_name;
    };

    void RebuildResults();

    std::vector<AppRecord> installed_apps_;
    std::string query_;
    std::vector<LensResultEntry> results_;
};

} // namespace prism::topbar
