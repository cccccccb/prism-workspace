#pragma once

#include "prism/protocols/shell.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::topbar {

struct AiPresenceState {
    bool active{false};
    std::string label;
};

class ShellHostModel {
public:
    static constexpr std::string_view kIdentityPanelId = "__prism_identity__";
    static constexpr std::uint32_t kTopbarSlotMask =
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::TopbarAi)) |
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::TopbarLeft)) |
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::TopbarCenter)) |
        (1U << static_cast<std::uint32_t>(proto::shell::Slot::TopbarRight));

    void ResetItems(const std::vector<proto::shell::ShellItem> &items);
    bool ApplySlotEvent(const proto::shell::SlotEvent &event);

    std::vector<proto::shell::ShellItem> ItemsForSlot(proto::shell::Slot slot) const;
    AiPresenceState ComputeAiPresence(bool wm_ai_active, std::string_view wm_ai_label) const;
    proto::shell::ShellPanel BuildIdentityPanel() const;

    const proto::shell::ShellItem *FindItem(std::string_view item_id) const noexcept;

    std::size_t TotalItems() const noexcept
    {
        return items_.size();
    }

    static double EstimatePanelHeight(const proto::shell::ShellPanel &panel) noexcept;

private:
    std::unordered_map<std::string, proto::shell::ShellItem> items_;
};

} // namespace prism::topbar
