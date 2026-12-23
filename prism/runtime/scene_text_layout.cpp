#include "prism/runtime/scene_snapshot.hpp"

#include "scene_build_p.hpp"
#include "scene_p.hpp"
#include "scene_text_preparation_p.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::runtime {

namespace {

using CaretStop = PreparedTextLayout::CaretStop;
using ShapedLine = PreparedTextLayout::ShapedLine;

struct ClusterPoint {
    std::uint32_t byte_offset{0};
    double x{0.0};
};

bool LayoutStyleMatches(const PreparedTextLayout &cached, const TextLayoutKey &key) noexcept
{
    return cached.scene == key.scene && cached.font == key.font && cached.kind == key.kind &&
           cached.font_spec == key.font_spec && cached.font_size == key.font_size &&
           cached.line_height == key.line_height && cached.tab_width == key.tab_width;
}

std::vector<LineSpan> BuildFallbackLines(std::string_view text, Kind kind)
{
    std::vector<LineSpan> out;
    if (kind == Kind::TextField) {
        out.push_back({0U, text.size(), 0U, 1U});
        return out;
    }

    std::size_t pos = 0U;
    std::uint64_t ver = 1U;
    while (pos < text.size()) {
        std::size_t end = pos;
        while (end < text.size() && text[end] != '\n' && text[end] != '\r') {
            ++end;
        }
        std::size_t nl = 0U;
        if (end < text.size()) {
            nl = (text[end] == '\r' && end + 1U < text.size() && text[end + 1U] == '\n') ? 2U : 1U;
        }
        out.push_back({pos, end - pos, nl, ver++});
        pos = end + nl;
    }
    if (out.empty() || out.back().newline_bytes > 0U) {
        out.push_back({text.size(), 0U, 0U, ver++});
    }
    return out;
}

std::vector<std::size_t> CollectGraphemeOffsets(std::string_view segment)
{
    std::vector<std::size_t> offsets;
    offsets.reserve(segment.size() + 1U);
    std::size_t pos = 0U;
    while (pos < segment.size()) {
        offsets.push_back(pos);
        const std::size_t next = TextBuffer::NextGrapheme(segment, pos);
        if (next <= pos) {
            break;
        }
        pos = next;
    }
    return offsets;
}

std::vector<ClusterPoint> CollectClusterMap(const ShapedText &shaped)
{
    std::vector<ClusterPoint> points;
    for (const auto &run : shaped.runs) {
        if (run.clusters.size() != run.glyphs.size()) {
            continue;
        }
        for (std::size_t i = 0; i < run.glyphs.size(); ++i) {
            points.push_back({run.clusters[i], run.glyphs[i].origin.x});
        }
    }
    if (points.empty()) {
        return points;
    }

    std::sort(points.begin(), points.end(), [](const ClusterPoint &a, const ClusterPoint &b) {
        return a.byte_offset != b.byte_offset ? a.byte_offset < b.byte_offset : a.x < b.x;
    });

    std::vector<ClusterPoint> unique;
    unique.reserve(points.size());
    for (const auto &pt : points) {
        if (unique.empty() || unique.back().byte_offset != pt.byte_offset) {
            unique.push_back(pt);
        }
    }
    return unique;
}

double InterpolateClusterX(const std::vector<ClusterPoint> &clusters, std::size_t rel_byte,
                           std::size_t seg_len, double seg_width) noexcept
{
    const auto it = std::lower_bound(
        clusters.begin(), clusters.end(), static_cast<std::uint32_t>(rel_byte),
        [](const ClusterPoint &pt, std::uint32_t key) { return pt.byte_offset < key; });
    if (it != clusters.end() && it->byte_offset == rel_byte) {
        return it->x;
    }
    if (it == clusters.begin()) {
        return 0.0;
    }
    const auto &prev = *(it - 1);
    const std::size_t next_byte = (it != clusters.end()) ? it->byte_offset : seg_len;
    const double next_x = (it != clusters.end()) ? it->x : seg_width;
    if (next_byte <= prev.byte_offset) {
        return prev.x;
    }
    const double t = static_cast<double>(rel_byte - prev.byte_offset) /
                     static_cast<double>(next_byte - prev.byte_offset);
    return prev.x + (next_x - prev.x) * t;
}

void AppendSegmentStops(std::string_view segment, std::size_t doc_base, double start_x,
                        const ShapedText &shaped, std::vector<CaretStop> &stops)
{
    const auto graphemes = CollectGraphemeOffsets(segment);
    if (graphemes.empty()) {
        return;
    }

    const auto clusters = CollectClusterMap(shaped);
    if (!clusters.empty()) {
        for (const std::size_t rel : graphemes) {
            const double local_x = InterpolateClusterX(clusters, rel, segment.size(), shaped.width);
            stops.push_back({doc_base + rel, start_x + local_x});
        }
        return;
    }

    const double step = shaped.width / static_cast<double>(graphemes.size());
    for (std::size_t i = 0; i < graphemes.size(); ++i) {
        stops.push_back({doc_base + graphemes[i], start_x + step * static_cast<double>(i)});
    }
}

void ShapeWholeEditorLine(const PreparedTextLayout &prepared, ShapedLine &line,
                          const ShapeText &shaper)
{
    line.shaped = {};
    line.stops.clear();
    const std::string_view slice = std::string_view(prepared.text).substr(line.start, line.length);

    const double tab_px = std::max(1.0, prepared.space * static_cast<double>(prepared.tab_width));
    double cursor_x = 0.0;
    std::size_t pos = 0U;

    while (pos < slice.size()) {
        if (slice[pos] == '\t') {
            line.stops.push_back({line.start + pos, cursor_x});
            cursor_x = (std::floor(cursor_x / tab_px) + 1.0) * tab_px;
            ++pos;
            continue;
        }
        std::size_t seg_end = slice.find('\t', pos);
        if (seg_end == std::string_view::npos) {
            seg_end = slice.size();
        }
        const std::string_view segment = slice.substr(pos, seg_end - pos);
        const ShapedText shaped = shaper(segment, prepared.font_spec);
        AppendSegmentStops(segment, line.start + pos, cursor_x, shaped, line.stops);
        line.shaped.AppendTranslated(shaped, cursor_x, 0.0);
        line.shaped.height = std::max(line.shaped.height, shaped.height);
        line.shaped.ascent = std::max(line.shaped.ascent, shaped.ascent);
        cursor_x += shaped.width;
        pos = seg_end;
    }

    line.stops.push_back({line.start + line.length, cursor_x});
    line.shaped.width = cursor_x;
    line.width = cursor_x;
    line.shaped_ready = true;
}

void EnsureLineShaped(const PreparedTextLayout &prepared, std::size_t line_index,
                      const ShapeText &shaper)
{
    std::lock_guard<std::mutex> lock(prepared.line_mu);
    auto &line = prepared.lines[line_index];
    if (line.shaped_ready) {
        return;
    }
    ShapeWholeEditorLine(prepared, line, shaper);
    prepared.maximum = std::max(prepared.maximum, line.width + prepared.space);
    ++prepared.shaped_line_count;
}

std::size_t FindLineForOffset(const PreparedTextLayout &prepared, std::size_t offset) noexcept
{
    if (prepared.lines.size() <= 1U) {
        return 0U;
    }
    const auto it =
        std::upper_bound(prepared.lines.begin(), prepared.lines.end(), offset,
                         [](std::size_t key, const ShapedLine &line) { return key < line.start; });
    if (it == prepared.lines.begin()) {
        return 0U;
    }
    return static_cast<std::size_t>((it - prepared.lines.begin()) - 1);
}

double LookupXOnLine(const ShapedLine &line, std::size_t offset) noexcept
{
    if (line.stops.empty()) {
        return 0.0;
    }
    const auto it =
        std::lower_bound(line.stops.begin(), line.stops.end(), offset,
                         [](const CaretStop &stop, std::size_t key) { return stop.offset < key; });
    if (it == line.stops.end()) {
        return line.stops.back().x;
    }
    return it->x;
}

std::pair<std::size_t, std::size_t> VisibleLineRange(const PreparedTextLayout &prepared,
                                                     double padding, double scroll_y,
                                                     double view_height) noexcept
{
    if (prepared.lines.empty() || prepared.height <= 0.0) {
        return {0U, 0U};
    }
    const double first_f = std::floor(std::max(0.0, scroll_y - padding) / prepared.height);
    const double last_f = std::ceil(std::max(0.0, scroll_y + view_height) / prepared.height) + 1.0;
    const auto first = std::min(prepared.lines.size(), static_cast<std::size_t>(first_f));
    const auto last = std::min(prepared.lines.size(), static_cast<std::size_t>(last_f));
    return {first, std::max(first, last)};
}

void AppendLineHitCells(const ShapedLine &line, double padding, double scroll_x, double screen_y,
                        double line_height, double space,
                        std::vector<std::pair<std::size_t, contracts::LogicalRect>> &output)
{
    for (std::size_t i = 0; i < line.stops.size(); ++i) {
        const double x = padding - scroll_x + line.stops[i].x;
        const double next_x =
            (i + 1U < line.stops.size()) ? line.stops[i + 1U].x : (line.stops[i].x + space);
        const double w = std::max(1.0, next_x - line.stops[i].x);
        output.emplace_back(line.stops[i].offset,
                            contracts::LogicalRect{x, screen_y, w, line_height});
    }
}

void AppendLineDecorations(const ShapedLine &line, const TextEditorProjectionInput &input,
                           double padding, double scroll_x, double screen_y, double line_height,
                           std::vector<std::pair<contracts::LogicalRect, contracts::Color>> &out)
{
    const std::size_t line_end = line.start + line.length;
    for (const auto &dec : input.decorations) {
        if (dec.end <= line.start || dec.start >= line_end) {
            continue;
        }
        const double x0 = LookupXOnLine(line, std::max(dec.start, line.start));
        const double x1 = LookupXOnLine(line, std::min(dec.end, line_end));
        const double w = std::max(2.0, x1 - x0);
        if (dec.kind == TextDecorationKind::Underline ||
            dec.kind == TextDecorationKind::CompositionUnderline) {
            out.emplace_back(contracts::LogicalRect{padding - scroll_x + x0,
                                                    screen_y + line_height - 2.0, w, 1.5},
                             dec.color);
        } else if (dec.kind == TextDecorationKind::BackgroundHighlight) {
            out.emplace_back(
                contracts::LogicalRect{padding - scroll_x + x0, screen_y, w, line_height},
                dec.color);
        }
    }
}

void CompareLineHitCells(
    const ShapedLine &line, double padding, double scroll_x, double screen_y, double line_height,
    double space, const std::vector<std::pair<std::size_t, contracts::LogicalRect>> *previous_cells,
    TextEditorProjectionResult &result)
{
    if (!previous_cells) {
        result.hit_count += line.stops.size();
        return;
    }
    for (std::size_t si = 0; si < line.stops.size(); ++si) {
        const double cx = padding - scroll_x + line.stops[si].x;
        const double next_x =
            (si + 1U < line.stops.size()) ? line.stops[si + 1U].x : (line.stops[si].x + space);
        const contracts::LogicalRect cell_rect{
            cx, screen_y, std::max(1.0, next_x - line.stops[si].x), line_height};
        result.cells_changed = result.cells_changed || result.hit_count >= previous_cells->size() ||
                               (*previous_cells)[result.hit_count].first != line.stops[si].offset ||
                               (*previous_cells)[result.hit_count].second != cell_rect;
        ++result.hit_count;
    }
}

void ProjectCompositionVisual(const CompositionState *composition,
                              const contracts::LogicalRect &caret, double line_height,
                              SnapshotNode &item, const ShapeText &shaper)
{
    if (!composition || !composition->Active()) {
        return;
    }
    const ShapedText preedit = shaper(composition->preedit_text, item.style.BuildFontSpec());
    if (preedit.Empty()) {
        return;
    }
    const double dy = std::max(0.0, (line_height - preedit.height) / 2.0);
    item.shaped.AppendTranslated(preedit, caret.x, caret.y + dy);
    item.text_decorations.emplace_back(contracts::LogicalRect{caret.x, caret.y + line_height - 2.0,
                                                              std::max(2.0, preedit.width), 1.5},
                                       item.style.foreground);
}

double ResolveEditorPadX(const Style &style) noexcept
{
    return style.padding_x < 0.0 ? style.padding : style.padding_x;
}

double ResolveEditorPadY(const Style &style) noexcept
{
    return style.padding_y < 0.0 ? style.padding : style.padding_y;
}

double ResolveEditorBaseY(const PreparedTextLayout &prepared, const SnapshotNode &item,
                          double pad_y) noexcept
{
    if (prepared.kind == Kind::TextField) {
        return std::max(0.0, (item.bounds.height - prepared.height) / 2.0);
    }
    return pad_y;
}

void ShapePlaceholder(SnapshotNode &item, double pad_x, double base_y, double line_height,
                      const ShapeText &shaper)
{
    item.placeholder_shaped = {};
    if (!item.text.empty() || item.placeholder.empty()) {
        return;
    }
    auto shaped = shaper(item.placeholder, item.style.BuildFontSpec());
    const double dy = base_y + std::max(0.0, (line_height - shaped.height) / 2.0);
    shaped.Translate(pad_x + 2.5, dy);
    item.placeholder_shaped = std::move(shaped);
}

void ReuseCachedLines(const PreparedTextLayout &cached, PreparedTextLayout &prepared)
{
    std::lock_guard<std::mutex> lock(cached.line_mu);
    std::unordered_map<std::uint64_t, const ShapedLine *> by_version;
    for (const auto &old_line : cached.lines) {
        if (old_line.shaped_ready && old_line.version != 0U) {
            by_version.emplace(old_line.version, &old_line);
        }
    }
    if (by_version.empty()) {
        return;
    }

    for (auto &line : prepared.lines) {
        const auto it = by_version.find(line.version);
        if (it == by_version.end() || it->second->length != line.length) {
            continue;
        }
        const ShapedLine &src = *it->second;
        line.width = src.width;
        line.shaped = src.shaped;
        line.stops = src.stops;
        const std::ptrdiff_t offset_delta =
            static_cast<std::ptrdiff_t>(line.start) - static_cast<std::ptrdiff_t>(src.start);
        if (offset_delta != 0) {
            for (auto &stop : line.stops) {
                stop.offset = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(stop.offset) +
                                                       offset_delta);
            }
        }
        line.shaped_ready = true;
        prepared.maximum = std::max(prepared.maximum, line.width + prepared.space);
    }
}

} // namespace

std::shared_ptr<const PreparedTextLayout>
PrepareTextLayout(const TextLayoutKey &key, std::string_view text, std::span<const LineSpan> lines,
                  const ShapeText &shaper, const std::shared_ptr<const PreparedTextLayout> &cached)
{
    if (cached && LayoutStyleMatches(*cached, key) &&
        ((key.document_version != 0U && cached->document_version == key.document_version) ||
         cached->text == text)) {
        return cached;
    }

    auto prepared = std::make_shared<PreparedTextLayout>();
    prepared->scene = key.scene;
    prepared->font = key.font;
    prepared->text = std::string(text);
    prepared->document_version = key.document_version;
    prepared->kind = key.kind;
    prepared->font_spec = key.font_spec;
    prepared->font_size = key.font_size;
    prepared->line_height = key.line_height;
    prepared->tab_width = key.tab_width > 0U ? key.tab_width : 4U;

    const bool reuse_style = cached && LayoutStyleMatches(*cached, key);
    if (reuse_style) {
        prepared->height = cached->height;
        prepared->space = cached->space;
    } else {
        const double font_height = shaper("Mg", prepared->font_spec).height;
        const double requested =
            prepared->line_height > 0.0 ? prepared->line_height : prepared->font_size * 1.5;
        prepared->height = std::max({1.0, font_height, requested});
        prepared->space = std::max(1.0, shaper(" ", prepared->font_spec).width);
    }
    prepared->maximum = prepared->space;

    std::vector<LineSpan> fallback_lines;
    std::span<const LineSpan> source_lines = lines;
    if (source_lines.empty() || key.kind == Kind::TextField) {
        fallback_lines = BuildFallbackLines(text, key.kind);
        source_lines = fallback_lines;
    }

    prepared->lines.reserve(source_lines.size());
    double y = 0.0;
    for (const auto &span : source_lines) {
        ShapedLine entry;
        entry.start = span.start;
        entry.length = span.length;
        entry.newline_bytes = span.newline_bytes;
        entry.version = key.kind == Kind::TextField ? key.document_version : span.version;
        entry.y = y;
        prepared->lines.push_back(std::move(entry));
        y += prepared->height;
    }
    prepared->content_height = std::max(prepared->height, y);

    if (cached && LayoutStyleMatches(*cached, key)) {
        ReuseCachedLines(*cached, *prepared);
    }
    return prepared;
}

TextEditorProjectionResult ProjectTextEditorVisual(
    const PreparedTextLayout &prepared, const TextEditorProjectionInput &input, SnapshotNode &item,
    const ShapeText &shaper,
    const std::vector<std::pair<std::size_t, contracts::LogicalRect>> *previous_cells)
{
    double scroll_x = input.scroll_x;
    double scroll_y = input.scroll_y;
    const double pad_x = ResolveEditorPadX(item.style);
    const double pad_y = ResolveEditorPadY(item.style);
    const double height = prepared.height;
    const double base_y = ResolveEditorBaseY(prepared, item, pad_y);
    const double width = std::max(1.0, item.bounds.width - 2.0 * pad_x);
    const double view_height = std::max(height, item.bounds.height - 2.0 * pad_y);

    const double caret_height =
        prepared.kind == Kind::TextField
            ? std::min(height, std::max(1.0, item.bounds.height - 2.0 * pad_y))
            : height;
    const double caret_inset_y = std::max(0.0, (height - caret_height) / 2.0);
    contracts::LogicalRect caret{0.0, caret_inset_y, 1.5, caret_height};
    if (!prepared.lines.empty()) {
        const std::size_t cursor_line = FindLineForOffset(prepared, input.cursor);
        EnsureLineShaped(prepared, cursor_line, shaper);
        const auto &line = prepared.lines[cursor_line];
        caret.x = LookupXOnLine(line, input.cursor);
        caret.y = line.y + caret_inset_y;
    }

    if (input.reveal) {
        scroll_x = std::clamp(scroll_x, caret.x - std::max(width, prepared.space) + prepared.space,
                              caret.x);
        scroll_y = std::clamp(scroll_y, caret.y - view_height + height, caret.y);
    }

    const auto [first_vis, last_vis] =
        VisibleLineRange(prepared, base_y, scroll_y, item.bounds.height);
    for (std::size_t li = first_vis; li < last_vis; ++li) {
        EnsureLineShaped(prepared, li, shaper);
    }

    scroll_x = std::clamp(scroll_x, 0.0, std::max(0.0, prepared.maximum - width));
    scroll_y = std::clamp(scroll_y, 0.0, std::max(0.0, prepared.content_height - view_height));

    item.shaped = {};
    item.text_selection.clear();
    item.text_decorations.clear();

    TextEditorProjectionResult result{scroll_x, scroll_y, 0, false};
    const std::size_t sel_start = std::min(input.cursor, input.anchor);
    const std::size_t sel_end = std::max(input.cursor, input.anchor);

    const auto [vis_begin, vis_end] =
        VisibleLineRange(prepared, base_y, scroll_y, item.bounds.height);
    for (std::size_t li = vis_begin; li < vis_end; ++li) {
        EnsureLineShaped(prepared, li, shaper);
        const auto &line = prepared.lines[li];
        const double screen_y = line.y + base_y - scroll_y;
        if (screen_y + height < 0.0 || screen_y > item.bounds.height) {
            continue;
        }

        CompareLineHitCells(line, pad_x, scroll_x, screen_y, height, prepared.space, previous_cells,
                            result);

        const std::size_t line_end_with_nl = line.start + line.length + line.newline_bytes;
        if (sel_end > sel_start && sel_end > line.start && sel_start < line_end_with_nl) {
            const double x0 = LookupXOnLine(line, std::max(sel_start, line.start));
            const double x1 = (sel_end > line.start + line.length)
                                  ? (line.width + prepared.space * 0.5)
                                  : LookupXOnLine(line, sel_end);
            item.text_selection.push_back(
                {pad_x - scroll_x + x0, screen_y, std::max(2.0, x1 - x0), height});
        }

        if (!input.decorations.empty()) {
            AppendLineDecorations(line, input, pad_x, scroll_x, screen_y, height,
                                  item.text_decorations);
        }

        if (!line.shaped.Empty()) {
            const double dy = prepared.line_height > 0.0
                                  ? (height - line.shaped.height) / 2.0
                                  : std::max(0.0, (height - line.shaped.height) / 2.0);
            item.shaped.AppendTranslated(line.shaped, pad_x - scroll_x, screen_y + dy);
        }
    }

    caret.x += pad_x - scroll_x;
    caret.y += base_y - scroll_y;
    item.text_caret = caret;
    ProjectCompositionVisual(input.composition, caret, height, item, shaper);
    ShapePlaceholder(item, pad_x, base_y, height, shaper);

    if (previous_cells) {
        result.cells_changed = result.cells_changed || previous_cells->size() != result.hit_count;
    }
    return result;
}

std::shared_ptr<const PreparedTextLayout> Scene::BuildPreparedTextLayout(const Node &node) const
{
    const auto &content = node.Content();
    const auto &editor = node.runtime.editor;
    const TextLayoutKey key{input_scene_id_,
                            font_,
                            content.kind,
                            content.style.BuildFontSpec(),
                            content.style.font_size,
                            content.style.line_height,
                            editor.DocumentVersion(),
                            editor.config.tab_width};
    return PrepareTextLayout(key, editor.Text(), editor.Lines(), shaper_,
                             node.runtime.text_preparation);
}

std::optional<Scene::PreparedTextVisualUpdate> Scene::ComputeTextVisual(const Node &node,
                                                                        SnapshotNode &item) const
{
    const auto prepared = BuildPreparedTextLayout(node);
    const bool layout_changed = prepared != node.runtime.text_preparation;
    const auto &editor = node.runtime.editor;

    const TextEditorProjectionInput input{
        editor.Cursor(), editor.Anchor(),      editor.scroll_x,      editor.scroll_y,
        editor.reveal,   editor.Decorations(), &editor.Composition()};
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
        const double pad_x = ResolveEditorPadX(item.style);
        const double pad_y = ResolveEditorPadY(item.style);
        const double base_y = ResolveEditorBaseY(*prepared, item, pad_y);
        update.hit_cells.reserve(projected.hit_count);
        const auto [vis_begin, vis_end] =
            VisibleLineRange(*prepared, base_y, projected.scroll_y, item.bounds.height);
        for (std::size_t li = vis_begin; li < vis_end; ++li) {
            const auto &line = prepared->lines[li];
            const double screen_y = line.y + base_y - projected.scroll_y;
            if (screen_y + prepared->height < 0.0 || screen_y > item.bounds.height) {
                continue;
            }
            AppendLineHitCells(line, pad_x, projected.scroll_x, screen_y, prepared->height,
                               prepared->space, update.hit_cells);
        }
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
