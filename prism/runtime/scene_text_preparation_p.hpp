#pragma once
#include "prism/runtime/scene.hpp"
#include "prism/runtime/text_buffer.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::runtime {

struct SnapshotNode;

// Line-oriented, lazily shaped, viewport-virtualized text editor layout.
// Unchanged lines carry their LineSpan::version across edits so HarfBuzz only
// reshapes dirty visible lines.
struct PreparedTextLayout {
    struct CaretStop {
        std::size_t offset{0}; // UTF-8 byte offset in document
        double x{0.0};         // X coordinate relative to line start
    };

    struct ShapedLine {
        std::size_t start{0};
        std::size_t length{0};
        std::size_t newline_bytes{0};
        std::uint64_t version{0};
        double y{0.0};
        double width{0.0};
        ShapedText shaped;
        std::vector<CaretStop> stops;
        bool shaped_ready{false};
    };

    std::uint64_t scene{};
    contracts::ResourceId font;
    std::string text;
    std::uint64_t document_version{0};
    Kind kind{};
    contracts::FontSpec font_spec{};
    double font_size{}, line_height{};
    std::uint8_t tab_width{4};
    double height{}, space{}, content_height{};
    mutable std::mutex line_mu;
    mutable double maximum{};
    mutable std::vector<ShapedLine> lines;
    mutable std::uint64_t shaped_line_count{0};
};

struct TextLayoutKey {
    std::uint64_t scene{};
    contracts::ResourceId font;
    Kind kind{};
    contracts::FontSpec font_spec{};
    double font_size{};
    double line_height{};
    std::uint64_t document_version{0};
    std::uint8_t tab_width{4};
};

struct TextEditorProjectionInput {
    std::size_t cursor{};
    std::size_t anchor{};
    double scroll_x{};
    double scroll_y{};
    bool reveal{};
    std::span<const TextSpanDecoration> decorations{};
    const CompositionState *composition{nullptr};
};

struct TextEditorProjectionResult {
    double scroll_x{};
    double scroll_y{};
    std::size_t hit_count{};
    bool cells_changed{};
};

std::shared_ptr<const PreparedTextLayout>
PrepareTextLayout(const TextLayoutKey &key, std::string_view text, std::span<const LineSpan> lines,
                  const ShapeText &shaper, const std::shared_ptr<const PreparedTextLayout> &cached);

TextEditorProjectionResult ProjectTextEditorVisual(
    const PreparedTextLayout &prepared, const TextEditorProjectionInput &input, SnapshotNode &item,
    const ShapeText &shaper,
    const std::vector<std::pair<std::size_t, contracts::LogicalRect>> *previous_cells = nullptr);

} // namespace prism::runtime
