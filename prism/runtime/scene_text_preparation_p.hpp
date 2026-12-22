#pragma once
#include "prism/runtime/scene.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::runtime {

struct SnapshotNode;

// Unscrolled text geometry. The Scene identity fences distinct shaping services;
// cursor, selection, padding and viewport are applied later and are not keys.
struct PreparedTextLayout {
    struct Cell {
        std::size_t offset{};
        contracts::LogicalRect bounds;
        std::optional<std::size_t> shape;
    };

    std::uint64_t scene{};
    contracts::ResourceId font;
    std::string text;
    Kind kind{};
    contracts::FontSpec font_spec{};
    double font_size{}, line_height{};
    double height{}, space{}, maximum{}, content_height{};
    std::vector<Cell> cells;
    std::vector<ShapedText> shapes;
};

struct TextLayoutKey {
    std::uint64_t scene{};
    contracts::ResourceId font;
    Kind kind{};
    contracts::FontSpec font_spec{};
    double font_size{};
    double line_height{};
};

struct TextEditorProjectionInput {
    std::size_t cursor{};
    std::size_t anchor{};
    double scroll_x{};
    double scroll_y{};
    bool reveal{};
};

struct TextEditorProjectionResult {
    double scroll_x{};
    double scroll_y{};
    std::size_t hit_count{};
    bool cells_changed{};
};

std::shared_ptr<const PreparedTextLayout>
PrepareTextLayout(const TextLayoutKey &key, std::string_view text, const ShapeText &shaper,
                  const std::shared_ptr<const PreparedTextLayout> &cached);

TextEditorProjectionResult ProjectTextEditorVisual(
    const PreparedTextLayout &prepared, const TextEditorProjectionInput &input, SnapshotNode &item,
    const ShapeText &shaper,
    const std::vector<std::pair<std::size_t, contracts::LogicalRect>> *previous_cells = nullptr);

} // namespace prism::runtime
