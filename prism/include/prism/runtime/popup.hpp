#pragma once

#include "prism/contracts/types.hpp"
#include "prism/ui/ui_enums.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace prism::runtime {

enum class PopupSide : std::uint8_t { Below, Above, Left, Right, Center, EdgePanel };

struct PopupPlacementRequest {
    contracts::LogicalRect available;
    contracts::LogicalRect anchor;
    contracts::LogicalSize desired;
    double minimum_width{0};  // 0 = no artificial minimum clamp beyond available space.
    double minimum_height{0}; // 0 = no artificial minimum clamp beyond available space.
    double margin{8};
    double gap{6};
    ui::PopupPlacement preferred_placement{ui::PopupPlacement::Auto};
    ui::PopupAnchorAlign anchor_align{ui::PopupAnchorAlign::Start};
};

struct PopupPlacement {
    contracts::LogicalRect bounds;
    PopupSide side{PopupSide::Below};
    bool width_constrained{false};
    bool height_constrained{false};
    contracts::LogicalRect effective_anchor;
    bool operator==(const PopupPlacement &) const = default;
};

// All rectangles use one owner-provided logical coordinate space. No output lookup occurs here.
std::optional<PopupPlacement> PlacePopup(const PopupPlacementRequest &request) noexcept;

struct PopupIdentity {
    std::uint64_t owner{0}; // Host-issued owner lifetime, not a reusable window index.
    std::uint64_t scene{0};
    contracts::NodeId anchor;
    bool operator==(const PopupIdentity &) const noexcept = default;
};

enum class PopupCloseReason { Escape, OutsidePress, Command, Unavailable, Replaced };

struct PopupEntry {
    std::uint64_t token{0};
    PopupIdentity identity;
    contracts::NodeId return_focus;
};

struct PopupClosure {
    PopupEntry entry;
    PopupCloseReason reason;
};

// Owner-thread policy core. Hit testing, event suppression and focus validation remain
// the responsibility of the input adapter. Closed entries are returned deepest first.
class PopupSession {
public:
    explicit PopupSession(std::uint64_t owner);
    std::optional<std::uint64_t> Open(PopupIdentity identity, contracts::NodeId return_focus,
                                      std::uint64_t parent = 0);
    bool Close(std::uint64_t token, PopupCloseReason reason);
    bool Escape();
    bool Command(std::uint64_t token);
    bool Invalidate(PopupIdentity identity);
    void CloseAll(PopupCloseReason reason);
    const std::vector<PopupEntry> &Entries() const noexcept;
    std::vector<PopupClosure> TakeClosures();

private:
    void CloseFrom(std::size_t index, PopupCloseReason reason);
    std::uint64_t owner_;
    std::uint64_t next_token_{1};
    std::vector<PopupEntry> entries_;
    std::vector<PopupClosure> closures_;
};

} // namespace prism::runtime
