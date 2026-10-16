#include "prism/runtime/scene_snapshot.hpp"
#include "scene_p.hpp"
#include <limits>

namespace prism::runtime {
void Scene::PrepareTextVisual(const Node &node, SnapshotNode &item)
{
    const auto &editor = node.runtime.editor;
    double scroll_x = editor.scroll_x, scroll_y = editor.scroll_y;
    const auto &text = editor.Text();
    const double padding = node.Content().style.padding;
    const double font_height = shaper_("Mg", node.Content().style.font_size).height;
    const double requested = node.Content().style.line_height > 0
                                 ? node.Content().style.line_height
                                 : node.Content().style.font_size * 1.5;
    const double height = std::max({1.0, font_height, requested});
    const double space = std::max(1.0, shaper_(" ", node.Content().style.font_size).width);
    const double width = std::max(1.0, node.layout.bounds.width - 2 * padding);
    const double view_height = std::max(height, node.layout.bounds.height - 2 * padding);
    std::vector<contracts::LogicalRect> cells;
    cells.reserve(text.size() + 1);
    std::vector<std::size_t> offsets;
    std::map<std::string, ShapedText> shapes;
    double x = 0, y = 0, maximum = 0;
    contracts::LogicalRect caret{0, 0, 1.5, height};

    for (std::size_t i = 0;;) {
        const auto next = TextBuffer::Next(text, i);
        const auto scalar = std::string_view(text).substr(i, next - i);
        const bool newline = scalar == "\n" || scalar == "\r\n";
        if (!scalar.empty() && !newline && scalar != "\r" && scalar != "\t" &&
            !shapes.contains(std::string(scalar))) {
            shapes.emplace(std::string(scalar), shaper_(scalar, node.Content().style.font_size));
        }
        const double advance = scalar.empty() || newline || scalar == "\r" ? space
                               : scalar == "\t"
                                   ? space * 4
                                   : std::max(1.0, shapes.at(std::string(scalar)).width);
        cells.push_back({x, y, advance, height});
        offsets.push_back(i);
        if (i == editor.Cursor()) {
            caret = {x, y, 1.5, height};
        }
        maximum = std::max(maximum, x + advance);
        if (i == text.size()) {
            break;
        }
        if (newline && node.Content().kind == Kind::TextArea) {
            x = 0;
            y += height;
        } else {
            x += advance;
        }
        i = next;
    }
    if (editor.reveal) {
        scroll_x = std::clamp(scroll_x, caret.x - std::max(width, space) + space, caret.x);
        scroll_y = std::clamp(scroll_y, caret.y - view_height + height, caret.y);
    }
    scroll_x = std::clamp(scroll_x, 0.0, std::max(0.0, maximum - width));
    scroll_y = std::clamp(scroll_y, 0.0, std::max(0.0, y + height - view_height));
    item.shaped = {};
    item.text_selection.clear();
    std::size_t hit_count = 0;
    const auto start = std::min(editor.Cursor(), editor.Anchor());
    const auto end = std::max(editor.Cursor(), editor.Anchor());
    for (std::size_t j = 0; j < cells.size(); ++j) {
        auto cell = cells[j];
        cell.x += padding - scroll_x;
        cell.y += padding - scroll_y;
        if (cell.y + height < 0 || cell.y > node.layout.bounds.height) {
            continue;
        }
        const auto offset = offsets[j];
        // Compact visible hit geometry in the existing scratch buffers. Reads
        // stay ahead of writes, so unchanged frames need no second cell vector.
        cells[hit_count] = cell;
        offsets[hit_count++] = offset;
        if (offset >= start && offset < end) {
            item.text_selection.push_back(cell);
        }
        if (cell.x + cell.width < 0 || cell.x > node.layout.bounds.width || offset == text.size()) {
            continue;
        }
        const auto scalar =
            std::string_view(text).substr(offset, TextBuffer::Next(text, offset) - offset);
        if (scalar == "\n" || scalar == "\r\n" || scalar == "\r" || scalar == "\t") {
            continue;
        }
        const auto &shaped = shapes.at(std::string(scalar));
        for (auto glyph : shaped.glyphs) {
            glyph.origin.x += cell.x;
            glyph.origin.y += cell.y;
            if (node.Content().style.line_height > 0) {
                glyph.origin.y += (height - shaped.height) / 2;
            }
            item.shaped.glyphs.push_back(glyph);
        }
    }
    caret.x += padding - scroll_x;
    caret.y += padding - scroll_y;
    item.text_caret = caret;

    bool cells_changed = node.runtime.text_cells.size() != hit_count;
    for (std::size_t i = 0; i < hit_count && !cells_changed; ++i) {
        cells_changed = node.runtime.text_cells[i].first != offsets[i] ||
                        node.runtime.text_cells[i].second != cells[i];
    }
    if (!cells_changed && !editor.reveal && editor.scroll_x == scroll_x &&
        editor.scroll_y == scroll_y) {
        return;
    }

    const bool replace_storage = cells_changed && node.runtime.text_cells.capacity() < hit_count;
    std::vector<std::pair<std::size_t, contracts::LogicalRect>> hit_cells;
    if (replace_storage) {
        hit_cells.reserve(hit_count);
        for (std::size_t i = 0; i < hit_count; ++i) {
            hit_cells.emplace_back(offsets[i], cells[i]);
        }
    }
    auto &runtime = EditNode(node.id)->runtime;
    if (replace_storage) {
        runtime.text_cells = std::move(hit_cells);
    } else if (cells_changed) {
        runtime.text_cells.clear();
        for (std::size_t i = 0; i < hit_count; ++i) {
            runtime.text_cells.emplace_back(offsets[i], cells[i]);
        }
    }
    runtime.editor.scroll_x = scroll_x;
    runtime.editor.scroll_y = scroll_y;
    runtime.editor.reveal = false;
}
} // namespace prism::runtime
