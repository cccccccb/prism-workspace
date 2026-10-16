#include "prism/runtime/scene_snapshot.hpp"
#include "scene_p.hpp"
#include "scene_text_preparation_p.hpp"
#include <map>

namespace prism::runtime {
namespace {
std::optional<contracts::LogicalRect> ProjectTextCell(const PreparedTextLayout::Cell &cell,
                                                      double padding, double scroll_x,
                                                      double scroll_y, double view_height)
{
    auto bounds = cell.bounds;
    bounds.x += padding - scroll_x;
    bounds.y += padding - scroll_y;
    if (bounds.y + bounds.height < 0 || bounds.y > view_height) {
        return std::nullopt;
    }
    return bounds;
}

void FillTextHitCells(const PreparedTextLayout &prepared, double padding, double scroll_x,
                      double scroll_y, double view_height,
                      std::vector<std::pair<std::size_t, contracts::LogicalRect>> &output)
{
    output.clear();
    for (const auto &cell : prepared.cells) {
        if (auto bounds = ProjectTextCell(cell, padding, scroll_x, scroll_y, view_height)) {
            output.emplace_back(cell.offset, *bounds);
        }
    }
}
} // namespace

std::shared_ptr<const PreparedTextLayout> Scene::PrepareTextLayout(const Node &node) const
{
    const auto &content = node.Content();
    const auto &text = node.runtime.editor.Text();
    const auto &cached = node.runtime.text_preparation;
    if (cached && cached->scene == input_scene_id_ && cached->font == font_ &&
        cached->text == text && cached->kind == content.kind &&
        cached->font_size == content.style.font_size &&
        cached->line_height == content.style.line_height) {
        return cached;
    }

    auto prepared = std::make_shared<PreparedTextLayout>();
    prepared->scene = input_scene_id_;
    prepared->font = font_;
    prepared->text = text;
    prepared->kind = content.kind;
    prepared->font_size = content.style.font_size;
    prepared->line_height = content.style.line_height;
    const double font_height = shaper_("Mg", prepared->font_size).height;
    const double requested =
        prepared->line_height > 0 ? prepared->line_height : prepared->font_size * 1.5;
    prepared->height = std::max({1.0, font_height, requested});
    prepared->space = std::max(1.0, shaper_(" ", prepared->font_size).width);
    prepared->cells.reserve(text.size() + 1);
    std::map<std::string, std::size_t, std::less<>> shapes;
    double x = 0, y = 0;
    for (std::size_t offset = 0;;) {
        const auto next = TextBuffer::Next(text, offset);
        const auto scalar = std::string_view(text).substr(offset, next - offset);
        const bool newline = scalar == "\n" || scalar == "\r\n";
        std::optional<std::size_t> shape;
        if (!scalar.empty() && !newline && scalar != "\r" && scalar != "\t") {
            auto found = shapes.find(scalar);
            if (found == shapes.end()) {
                const auto index = prepared->shapes.size();
                prepared->shapes.push_back(shaper_(scalar, prepared->font_size));
                found = shapes.emplace(std::string(scalar), index).first;
            }
            shape = found->second;
        }
        const double advance = shape            ? std::max(1.0, prepared->shapes[*shape].width)
                               : scalar == "\t" ? prepared->space * 4
                                                : prepared->space;
        prepared->cells.push_back({offset, {x, y, advance, prepared->height}, shape});
        prepared->maximum = std::max(prepared->maximum, x + advance);
        if (offset == text.size()) {
            break;
        }
        if (newline && prepared->kind == Kind::TextArea) {
            x = 0;
            y += prepared->height;
        } else {
            x += advance;
        }
        offset = next;
    }
    prepared->content_height = y + prepared->height;
    // Publish only complete results. A failed shaper leaves the old memo intact.
    node.runtime.text_preparation = prepared;
    return prepared;
}

void Scene::PrepareTextVisual(const Node &node, SnapshotNode &item)
{
    const auto prepared = PrepareTextLayout(node);
    const auto &editor = node.runtime.editor;
    double scroll_x = editor.scroll_x, scroll_y = editor.scroll_y;
    const double padding = node.Content().style.padding;
    const double height = prepared->height;
    const double width = std::max(1.0, node.layout.bounds.width - 2 * padding);
    const double view_height = std::max(height, node.layout.bounds.height - 2 * padding);
    contracts::LogicalRect caret{0, 0, 1.5, height};
    const auto cursor =
        std::lower_bound(prepared->cells.begin(), prepared->cells.end(), editor.Cursor(),
                         [](const auto &cell, std::size_t offset) { return cell.offset < offset; });
    if (cursor != prepared->cells.end() && cursor->offset == editor.Cursor()) {
        caret.x = cursor->bounds.x;
        caret.y = cursor->bounds.y;
    }
    if (editor.reveal) {
        scroll_x = std::clamp(
            scroll_x, caret.x - std::max(width, prepared->space) + prepared->space, caret.x);
        scroll_y = std::clamp(scroll_y, caret.y - view_height + height, caret.y);
    }
    scroll_x = std::clamp(scroll_x, 0.0, std::max(0.0, prepared->maximum - width));
    scroll_y = std::clamp(scroll_y, 0.0, std::max(0.0, prepared->content_height - view_height));
    item.shaped = {};
    item.text_selection.clear();
    std::size_t hit_count = 0;
    bool cells_changed = false;
    const auto start = std::min(editor.Cursor(), editor.Anchor());
    const auto end = std::max(editor.Cursor(), editor.Anchor());
    for (const auto &cell : prepared->cells) {
        const auto bounds =
            ProjectTextCell(cell, padding, scroll_x, scroll_y, node.layout.bounds.height);
        if (!bounds) {
            continue;
        }
        cells_changed = cells_changed || hit_count >= node.runtime.text_cells.size() ||
                        node.runtime.text_cells[hit_count].first != cell.offset ||
                        node.runtime.text_cells[hit_count].second != *bounds;
        ++hit_count;
        if (cell.offset >= start && cell.offset < end) {
            item.text_selection.push_back(*bounds);
        }
        if (bounds->x + bounds->width < 0 || bounds->x > node.layout.bounds.width || !cell.shape) {
            continue;
        }
        const auto &shaped = prepared->shapes[*cell.shape];
        for (auto glyph : shaped.glyphs) {
            glyph.origin.x += bounds->x;
            glyph.origin.y += bounds->y;
            if (prepared->line_height > 0) {
                glyph.origin.y += (height - shaped.height) / 2;
            }
            item.shaped.glyphs.push_back(glyph);
        }
    }
    caret.x += padding - scroll_x;
    caret.y += padding - scroll_y;
    item.text_caret = caret;

    cells_changed = cells_changed || node.runtime.text_cells.size() != hit_count;
    if (!cells_changed && !editor.reveal && editor.scroll_x == scroll_x &&
        editor.scroll_y == scroll_y) {
        return;
    }

    const bool replace_storage = cells_changed && node.runtime.text_cells.capacity() < hit_count;
    std::vector<std::pair<std::size_t, contracts::LogicalRect>> hit_cells;
    if (replace_storage) {
        hit_cells.reserve(hit_count);
        FillTextHitCells(*prepared, padding, scroll_x, scroll_y, node.layout.bounds.height,
                         hit_cells);
    }
    auto &runtime = EditNode(node.id)->runtime;
    if (replace_storage) {
        runtime.text_cells = std::move(hit_cells);
    } else if (cells_changed) {
        FillTextHitCells(*prepared, padding, scroll_x, scroll_y, node.layout.bounds.height,
                         runtime.text_cells);
    }
    runtime.editor.scroll_x = scroll_x;
    runtime.editor.scroll_y = scroll_y;
    runtime.editor.reveal = false;
}
} // namespace prism::runtime
