#include "lens_model.hpp"
#include "blueprint_model.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace prism::topbar {

namespace {

constexpr std::size_t kMaxVisibleResults = 3;

struct BuiltinCommandSpec {
    std::int64_t id;
    LensItemKind kind;
    std::string_view title;
    std::string_view keywords;
    std::string_view category;
    std::string_view icon;
    std::string_view payload;
    WmPreset preset;
};

constexpr std::array<BuiltinCommandSpec, 10> kBuiltinCommands = {{
    {1001, LensItemKind::ApplyPreset, "Auto BSP Layout", "auto bsp tile default", "Layout", "grid",
     "auto_bsp", WmPreset::AutoBsp},
    {1002, LensItemKind::ApplyPreset, "Master + Stack Layout", "master stack main", "Layout",
     "split-horizontal", "master_stack", WmPreset::MasterStack},
    {1003, LensItemKind::ApplyPreset, "Equal Columns Layout", "columns cols vertical", "Layout",
     "split-vertical", "columns", WmPreset::Columns},
    {1004, LensItemKind::ApplyPreset, "2x2 Grid Layout", "grid matrix four", "Layout", "layers",
     "grid", WmPreset::Grid},
    {1005, LensItemKind::Equalize, "Equalize 50 : 50 Ratios", "equalize balance reset 50", "Layout",
     "refresh", "", WmPreset::AutoBsp},
    {1006, LensItemKind::FlipAxis, "Flip Split Axis (H / V)", "flip rotate split axis", "Layout",
     "split-horizontal", "", WmPreset::AutoBsp},
    {1007, LensItemKind::Screenshot, "Capture Desktop Screenshot", "screenshot capture snap png",
     "Action", "monitor", "", WmPreset::AutoBsp},
    {1008, LensItemKind::SwitchWorkspace, "Switch to Workspace 1", "workspace 1 ws1", "Space",
     "layers", "1", WmPreset::AutoBsp},
    {1009, LensItemKind::SwitchWorkspace, "Switch to Workspace 2", "workspace 2 ws2", "Space",
     "layers", "2", WmPreset::AutoBsp},
    {1010, LensItemKind::SetColorScheme, "Switch Light / Dark Scheme", "light dark theme scheme",
     "Theme", "sun", "toggle", WmPreset::AutoBsp},
}};

std::string LowerAscii(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (const unsigned char ch : text) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

int MatchScore(std::string_view haystack_lower, std::string_view needle_lower) noexcept
{
    if (needle_lower.empty()) {
        return 1;
    }
    const std::size_t pos = haystack_lower.find(needle_lower);
    if (pos == std::string_view::npos) {
        return 0;
    }
    if (pos == 0) {
        return 100;
    }
    return 50;
}

bool IsShellUtilityApp(std::string_view app_id) noexcept
{
    return app_id == "prism_topbar" || app_id == "prism_dock" || app_id == "prism_desktop";
}

} // namespace

LensModel::LensModel()
{
    installed_apps_ = {
        {"prism_notepad", "Prism Notepad", "document"},
        {"demo_player", "Prism Music", "music"},
        {"demo_settings", "Prism Settings", "settings"},
    };
    RebuildResults();
}

void LensModel::SetInstalledApps(const std::vector<proto::apps::InstalledApp> &apps)
{
    std::vector<AppRecord> filtered;
    filtered.reserve(apps.size());
    for (const auto &app : apps) {
        if (app.app_id.empty() || IsShellUtilityApp(app.app_id)) {
            continue;
        }
        AppRecord rec;
        rec.app_id = app.app_id;
        rec.name = app.name.empty() ? app.app_id : app.name;
        rec.icon_name = std::string(BlueprintModel::IconForAppId(app.app_id));
        filtered.push_back(std::move(rec));
    }

    if (!filtered.empty()) {
        installed_apps_ = std::move(filtered);
        RebuildResults();
    }
}

void LensModel::SetQuery(std::string_view query)
{
    if (query_ == query) {
        return;
    }
    query_.assign(query);
    RebuildResults();
}

std::optional<LensResultEntry> LensModel::FindResult(std::int64_t item_id) const
{
    for (const auto &entry : results_) {
        if (entry.item_id == item_id) {
            return entry;
        }
    }
    return std::nullopt;
}

void LensModel::RebuildResults()
{
    struct ScoredEntry {
        int score{0};
        LensResultEntry entry;
    };

    const std::string needle = LowerAscii(query_);
    std::vector<ScoredEntry> candidates;
    candidates.reserve(installed_apps_.size() + kBuiltinCommands.size());

    std::int64_t app_index = 1;
    for (const auto &app : installed_apps_) {
        const std::string hay = LowerAscii(app.name) + " " + LowerAscii(app.app_id);
        const int score = MatchScore(hay, needle);
        if (score > 0) {
            LensResultEntry entry;
            entry.item_id = app_index;
            entry.kind = LensItemKind::LaunchApp;
            entry.title = app.name;
            entry.category = "App";
            entry.icon_name = app.icon_name;
            entry.payload = app.app_id;
            candidates.push_back({score + 10, std::move(entry)});
        }
        ++app_index;
    }

    for (const auto &cmd : kBuiltinCommands) {
        if (needle.empty()) {
            continue;
        }
        const std::string hay = LowerAscii(cmd.title) + " " + LowerAscii(cmd.keywords);
        const int score = MatchScore(hay, needle);
        if (score > 0) {
            LensResultEntry entry;
            entry.item_id = cmd.id;
            entry.kind = cmd.kind;
            entry.title = std::string(cmd.title);
            entry.category = std::string(cmd.category);
            entry.icon_name = std::string(cmd.icon);
            entry.payload = std::string(cmd.payload);
            entry.preset = cmd.preset;
            candidates.push_back({score, std::move(entry)});
        }
    }

    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const ScoredEntry &a, const ScoredEntry &b) { return a.score > b.score; });

    results_.clear();
    const std::size_t limit = std::min(kMaxVisibleResults, candidates.size());
    results_.reserve(limit);
    for (std::size_t i = 0; i < limit; ++i) {
        results_.push_back(std::move(candidates[i].entry));
    }
}

} // namespace prism::topbar
