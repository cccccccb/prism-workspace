#include "prism/runtime/scene_snapshot.hpp"

#include "scene_build_p.hpp"
#include "scene_p.hpp"
#include "scene_text_preparation_p.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace prism::runtime {
static std::optional<contracts::LogicalRect> ProjectTextCell(const PreparedTextLayout::Cell &cell,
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

static void FillTextHitCells(const PreparedTextLayout &prepared, double padding, double scroll_x,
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

std::shared_ptr<const PreparedTextLayout> Scene::BuildPreparedTextLayout(const Node &node) const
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
    return prepared;
}

std::optional<Scene::PreparedTextVisualUpdate> Scene::ComputeTextVisual(const Node &node,
                                                                        SnapshotNode &item) const
{
    const auto prepared = BuildPreparedTextLayout(node);
    const bool layout_changed = prepared != node.runtime.text_preparation;
    const auto &editor = node.runtime.editor;
    double scroll_x = editor.scroll_x;
    double scroll_y = editor.scroll_y;
    const double padding = node.Content().style.padding;
    const double height = prepared->height;
    const double width = std::max(1.0, item.bounds.width - 2 * padding);
    const double view_height = std::max(height, item.bounds.height - 2 * padding);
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
        const auto bounds = ProjectTextCell(cell, padding, scroll_x, scroll_y, item.bounds.height);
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
        if (bounds->x + bounds->width < 0 || bounds->x > item.bounds.width || !cell.shape) {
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
    const bool scroll_changed = editor.scroll_x != scroll_x || editor.scroll_y != scroll_y;
    const bool clear_reveal = editor.reveal;
    if (!layout_changed && !cells_changed && !scroll_changed && !clear_reveal) {
        return std::nullopt;
    }

    PreparedTextVisualUpdate update;
    update.id = node.id;
    update.layout = prepared;
    update.scroll_x = scroll_x;
    update.scroll_y = scroll_y;
    update.layout_changed = layout_changed;
    update.cells_changed = cells_changed;
    update.scroll_changed = scroll_changed;
    update.clear_reveal = clear_reveal;
    if (cells_changed) {
        update.hit_cells.reserve(hit_count);
        FillTextHitCells(*prepared, padding, scroll_x, scroll_y, item.bounds.height,
                         update.hit_cells);
    }
    return update;
}

void Scene::ApplyTextVisualUpdate(PreparedTextVisualUpdate &&update)
{
    auto *node = EditNode(update.id);
    if (!node) {
        return;
    }
    if (update.layout_changed && update.layout) {
        node->runtime.text_preparation = std::move(update.layout);
    }
    if (update.cells_changed) {
        node->runtime.text_cells = std::move(update.hit_cells);
    }
    if (update.scroll_changed) {
        node->runtime.editor.scroll_x = update.scroll_x;
        node->runtime.editor.scroll_y = update.scroll_y;
    }
    if (update.clear_reveal) {
        node->runtime.editor.reveal = false;
    }
}
} // namespace prism::runtime
