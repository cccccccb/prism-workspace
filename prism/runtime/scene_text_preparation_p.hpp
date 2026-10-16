#pragma once
#include "prism/runtime/scene.hpp"
#include <optional>
#include <string>
#include <vector>

namespace prism::runtime {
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
    double font_size{}, line_height{};
    double height{}, space{}, maximum{}, content_height{};
    std::vector<Cell> cells;
    std::vector<ShapedText> shapes;
};
} // namespace prism::runtime
