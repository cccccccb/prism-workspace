#pragma once

#include "prism/contracts/shortcut_keys.hpp"
#include "prism/protocols/shortcuts.hpp"

#include <string_view>

namespace prism::dock {

inline constexpr std::string_view kSchemeSettingKey = "system.theme.color_scheme";
inline constexpr std::string_view kDndSettingKey = "system.notify.dnd";
inline constexpr std::string_view kShortcutAiLens = "dock.ai_lens.toggle";
inline constexpr std::string_view kShortcutAppCenter = "dock.app_center.toggle";
inline constexpr std::string_view kPopupAiLens = "open_ai_lens";
inline constexpr std::string_view kPopupAppCenter = "open_app_center";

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
