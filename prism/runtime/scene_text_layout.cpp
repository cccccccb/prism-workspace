#include "prism/runtime/scene_snapshot.hpp"

#include "scene_build_p.hpp"
#include "scene_p.hpp"
#include "scene_text_preparation_p.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace prism::runtime {

namespace {

std::optional<contracts::LogicalRect> ProjectTextCell(const PreparedTextLayout::Cell &cell,
                                                      double padding, double scroll_x,
                                                      double scroll_y, double view_height)
{
    auto bounds = cell.bounds;
    bounds.x += padding - scroll_x;
    bounds.y += padding - scroll_y;
    if (bounds.y + bounds.height < 0.0 || bounds.y > view_height) {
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

void ShapePlaceholder(SnapshotNode &item, double padding, double line_height,
                      const ShapeText &shaper)
{
    item.placeholder_shaped = {};
    if (!item.text.empty() || item.placeholder.empty()) {
        return;
    }
    auto shaped = shaper(item.placeholder, item.style.BuildFontSpec());
    const double dy = padding + std::max(0.0, (line_height - shaped.height) / 2.0);
    shaped.Translate(padding, dy);
    item.placeholder_shaped = std::move(shaped);
}

} // namespace

std::shared_ptr<const PreparedTextLayout>
PrepareTextLayout(const TextLayoutKey &key, std::string_view text, const ShapeText &shaper,
                  const std::shared_ptr<const PreparedTextLayout> &cached)
{
    if (cached && cached->scene == key.scene && cached->font == key.font && cached->text == text &&
        cached->kind == key.kind && cached->font_spec == key.font_spec &&
        cached->font_size == key.font_size && cached->line_height == key.line_height) {
        return cached;
    }

    auto prepared = std::make_shared<PreparedTextLayout>();
    prepared->scene = key.scene;
    prepared->font = key.font;
    prepared->text = std::string(text);
    prepared->kind = key.kind;
    prepared->font_spec = key.font_spec;
    prepared->font_size = key.font_size;
    prepared->line_height = key.line_height;

    const double font_height = shaper("Mg", prepared->font_spec).height;
    const double requested =
        prepared->line_height > 0 ? prepared->line_height : prepared->font_size * 1.5;
    prepared->height = std::max({1.0, font_height, requested});
    prepared->space = std::max(1.0, shaper(" ", prepared->font_spec).width);
    prepared->cells.reserve(text.size() + 1);

    std::map<std::string, std::size_t, std::less<>> shapes;
    double x = 0.0;
    double y = 0.0;
    for (std::size_t offset = 0;;) {
        const auto next = TextBuffer::Next(text, offset);
        const auto scalar = text.substr(offset, next - offset);
        const bool newline = scalar == "\n" || scalar == "\r\n";

        std::optional<std::size_t> shape;
        if (!scalar.empty() && !newline && scalar != "\r" && scalar != "\t") {
            auto found = shapes.find(scalar);
            if (found == shapes.end()) {
                const auto index = prepared->shapes.size();
                prepared->shapes.push_back(shaper(scalar, prepared->font_spec));
                found = shapes.emplace(std::string(scalar), index).first;
            }
            shape = found->second;
        }

        const double advance = shape            ? std::max(1.0, prepared->shapes[*shape].width)
                               : scalar == "\t" ? prepared->space * 4.0
                                                : prepared->space;
        prepared->cells.push_back({offset, {x, y, advance, prepared->height}, shape});
        prepared->maximum = std::max(prepared->maximum, x + advance);
        if (offset == text.size()) {
            break;
        }
        if (newline && prepared->kind == Kind::TextArea) {
            x = 0.0;
            y += prepared->height;
        } else {
            x += advance;
        }
        offset = next;
    }
    prepared->content_height = y + prepared->height;
    return prepared;
}

TextEditorProjectionResult ProjectTextEditorVisual(
    const PreparedTextLayout &prepared, const TextEditorProjectionInput &input, SnapshotNode &item,
    const ShapeText &shaper,
    const std::vector<std::pair<std::size_t, contracts::LogicalRect>> *previous_cells)
{
    double scroll_x = input.scroll_x;
    double scroll_y = input.scroll_y;
    const double padding = item.style.padding;
    const double height = prepared.height;
    const double width = std::max(1.0, item.bounds.width - 2.0 * padding);
    const double view_height = std::max(height, item.bounds.height - 2.0 * padding);

    contracts::LogicalRect caret{0.0, 0.0, 1.5, height};
    const auto cursor =
        std::lower_bound(prepared.cells.begin(), prepared.cells.end(), input.cursor,
                         [](const auto &cell, std::size_t offset) { return cell.offset < offset; });
    if (cursor != prepared.cells.end() && cursor->offset == input.cursor) {
        caret.x = cursor->bounds.x;
        caret.y = cursor->bounds.y;
    }

    if (input.reveal) {
        scroll_x = std::clamp(scroll_x, caret.x - std::max(width, prepared.space) + prepared.space,
                              caret.x);
        scroll_y = std::clamp(scroll_y, caret.y - view_height + height, caret.y);
    }
    scroll_x = std::clamp(scroll_x, 0.0, std::max(0.0, prepared.maximum - width));
    scroll_y = std::clamp(scroll_y, 0.0, std::max(0.0, prepared.content_height - view_height));

    item.shaped = {};
    item.text_selection.clear();

    TextEditorProjectionResult result{scroll_x, scroll_y, 0, false};
    const std::size_t sel_start = std::min(input.cursor, input.anchor);
    const std::size_t sel_end = std::max(input.cursor, input.anchor);

    for (const auto &cell : prepared.cells) {
        const auto bounds = ProjectTextCell(cell, padding, scroll_x, scroll_y, item.bounds.height);
        if (!bounds) {
            continue;
        }
        if (previous_cells) {
            result.cells_changed = result.cells_changed ||
                                   result.hit_count >= previous_cells->size() ||
                                   (*previous_cells)[result.hit_count].first != cell.offset ||
                                   (*previous_cells)[result.hit_count].second != *bounds;
        }
        ++result.hit_count;

        if (cell.offset >= sel_start && cell.offset < sel_end) {
            item.text_selection.push_back(*bounds);
        }
        if (bounds->x + bounds->width < 0.0 || bounds->x > item.bounds.width || !cell.shape) {
            continue;
        }

        const auto &shaped = prepared.shapes[*cell.shape];
        const double dy = prepared.line_height > 0.0
                              ? (height - shaped.height) / 2.0
                              : std::max(0.0, (height - shaped.height) / 2.0);
        item.shaped.AppendTranslated(shaped, bounds->x, bounds->y + dy);
    }

    caret.x += padding - scroll_x;
    caret.y += padding - scroll_y;
    item.text_caret = caret;

    ShapePlaceholder(item, padding, height, shaper);

    if (previous_cells) {
        result.cells_changed = result.cells_changed || previous_cells->size() != result.hit_count;
    }
    return result;
}

std::shared_ptr<const PreparedTextLayout> Scene::BuildPreparedTextLayout(const Node &node) const
{
    const auto &content = node.Content();
    const TextLayoutKey key{input_scene_id_,
                            font_,
                            content.kind,
                            content.style.BuildFontSpec(),
                            content.style.font_size,
                            content.style.line_height};
    return PrepareTextLayout(key, node.runtime.editor.Text(), shaper_,
                             node.runtime.text_preparation);
}

std::optional<Scene::PreparedTextVisualUpdate> Scene::ComputeTextVisual(const Node &node,
                                                                        SnapshotNode &item) const
{
    const auto prepared = BuildPreparedTextLayout(node);
    const bool layout_changed = prepared != node.runtime.text_preparation;
    const auto &editor = node.runtime.editor;

    const TextEditorProjectionInput input{editor.Cursor(), editor.Anchor(), editor.scroll_x,
                                          editor.scroll_y, editor.reveal};
    const auto projected =
        ProjectTextEditorVisual(*prepared, input, item, shaper_, &node.runtime.text_cells);

    const bool scroll_changed =
        editor.scroll_x != projected.scroll_x || editor.scroll_y != projected.scroll_y;
    const bool clear_reveal = editor.reveal;
    if (!layout_changed && !projected.cells_changed && !scroll_changed && !clear_reveal) {
        return std::nullopt;
    }

    PreparedTextVisualUpdate update;
    update.id = node.id;
    update.layout = prepared;
    update.scroll_x = projected.scroll_x;
    update.scroll_y = projected.scroll_y;
    update.layout_changed = layout_changed;
    update.cells_changed = projected.cells_changed;
    update.scroll_changed = scroll_changed;
    update.clear_reveal = clear_reveal;
    if (projected.cells_changed) {
        update.hit_cells.reserve(projected.hit_count);
        FillTextHitCells(*prepared, item.style.padding, projected.scroll_x, projected.scroll_y,
                         item.bounds.height, update.hit_cells);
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
