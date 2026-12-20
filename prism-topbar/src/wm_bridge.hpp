#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace prism::topbar {

enum class WmPreset : std::uint8_t {
    AutoBsp = 0,
    MasterStack,
    Columns,
    Rows,
    Grid,
};

enum class BlueprintDropZone : std::uint8_t {
    Center = 0,
    Left,
    Right,
    Up,
    Down,
};

struct ScreenshotFeedback {
    bool ok{false};
    std::string summary;
};

class WmBridge {
public:
    WmBridge() = default;

    bool ApplyPreset(WmPreset preset) const;
    bool Equalize() const;
    bool FocusNode(std::uint64_t node_id) const;
    bool FlipAxis(std::uint64_t parent_node_id) const;
    bool MoveNode(std::uint64_t source_node_id, std::uint64_t target_node_id,
                  BlueprintDropZone zone) const;
    bool SetBoundaryRatio(std::uint64_t boundary_id, double ratio) const;
    bool HighlightBlueprint(std::uint64_t node_id, bool dragging = false) const;
    bool ClearBlueprintHighlight(bool dragging = false) const;
    bool SwitchWorkspace(std::string_view name) const;
    ScreenshotFeedback CaptureScreenshot() const;

    static std::string_view PresetToken(WmPreset preset) noexcept;
    static std::string_view PresetDisplayName(WmPreset preset) noexcept;
    static WmPreset ParsePresetToken(std::string_view token) noexcept;
    static WmPreset PresetFromCode(std::uint32_t code) noexcept;

private:
    bool SendWmCommand(std::string_view command_line) const;
};

} // namespace prism::topbar
