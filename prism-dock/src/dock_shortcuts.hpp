#pragma once

#include "prism/contracts/shortcut_keys.hpp"
#include "prism/protocols/shortcuts.hpp"

#include <dlfcn.h>
#include <filesystem>
#include <string_view>

namespace prism::dock {

inline constexpr std::string_view kPinnedSettingKey = "shell.dock.pinned_apps";
inline constexpr std::string_view kSchemeSettingKey = "system.theme.color_scheme";
inline constexpr std::string_view kDndSettingKey = "system.notify.dnd";
inline constexpr std::string_view kShortcutAiLens = "dock.ai_lens.toggle";
inline constexpr std::string_view kShortcutAppCenter = "dock.app_center.toggle";
inline constexpr std::string_view kPopupAiLens = "open_ai_lens";
inline constexpr std::string_view kPopupAppCenter = "open_app_center";

inline std::filesystem::path ResolveDefaultPinsPath()
{
    Dl_info info{};
    if (::dladdr(reinterpret_cast<const void *>(&ResolveDefaultPinsPath), &info) != 0 &&
        info.dli_fname && *info.dli_fname) {
        const auto candidate =
            std::filesystem::path(info.dli_fname).parent_path() / "assets" / "default_pins.json";
        std::error_code ec;
        if (std::filesystem::exists(candidate, ec)) {
            return candidate;
        }
    }
    return "/usr/share/prism/apps/prism_dock/assets/default_pins.json";
}

inline proto::shortcuts::Register BuildDockShortcutsRequest()
{
    proto::shortcuts::Register req;

    proto::shortcuts::ShortcutSpec ai{};
    ai.shortcut_id = std::string(kShortcutAiLens);
    ai.title = "Toggle Prism AI Lens";
    ai.category = "Shell";
    ai.default_combo.modifiers = contracts::kShortcutModSuper;
    ai.default_combo.keysym = contracts::kKeySpace;
    ai.scope = proto::shortcuts::ShortcutScope::SystemShell;
    req.items.push_back(std::move(ai));

    proto::shortcuts::ShortcutSpec apps{};
    apps.shortcut_id = std::string(kShortcutAppCenter);
    apps.title = "Toggle Applications";
    apps.category = "Shell";
    apps.default_combo.modifiers = contracts::kShortcutModSuper;
    apps.default_combo.keysym = contracts::kKeyA;
    apps.scope = proto::shortcuts::ShortcutScope::SystemShell;
    req.items.push_back(std::move(apps));

    return req;
}

} // namespace prism::dock
