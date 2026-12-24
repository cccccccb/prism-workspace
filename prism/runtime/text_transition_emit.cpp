#include "text_transition_emit_p.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace prism::runtime {
namespace {

contracts::DrawGlyphRun MakeGlyphRun(contracts::ResourceId run_font, contracts::Color color,
                                     double font_size, std::size_t capacity)
{
    contracts::DrawGlyphRun cmd;
    cmd.font = run_font;
    cmd.color = color;
    cmd.font_size = font_size;
    cmd.glyphs.reserve(capacity);
    return cmd;
}

contracts::Color ScaleAlpha(contracts::Color base, double factor) noexcept
{
    const double clamped = std::clamp(factor, 0.0, 1.0);
    base.a = static_cast<std::uint8_t>(std::lround(static_cast<double>(base.a) * clamped));
    return base;
}

bool HasSimpleAscendingClusters(const ShapedGlyphRun &run, std::size_t text_size) noexcept
{
    if (run.glyphs.empty() || run.glyphs.size() != run.clusters.size()) {
        return false;
    }
    for (std::size_t i = 0; i < run.clusters.size(); ++i) {
        if (run.clusters[i] >= text_size) {
            return false;
        }
        if (i > 0 && run.clusters[i] <= run.clusters[i - 1]) {
            return false;
        }
    }
    return true;
}

std::string_view ClusterSlice(std::string_view text, const ShapedGlyphRun &run,
                              std::size_t index) noexcept
{
    const std::size_t start = run.clusters[index];
    const std::size_t end =
        (index + 1U < run.clusters.size()) ? run.clusters[index + 1U] : text.size();
    return text.substr(start, end - start);
}

void EmitShiftedRuns(const RenderNode &node, const ShapedText &shaped, double font_size,
                     contracts::ResourceId fallback_font, contracts::Color color, double dx,
                     double dy, contracts::DisplayList &out)
{
    if (color.a == 0U) {
        return;
    }
    for (const auto &shaped_run : shaped.runs) {
        if (shaped_run.glyphs.empty()) {
            continue;
        }
        contracts::DrawGlyphRun run;
        run.font = shaped_run.font ? shaped_run.font : fallback_font;
        run.color = color;
        run.font_size = font_size;
        run.glyphs = shaped_run.glyphs;
        for (auto &glyph : run.glyphs) {
            glyph.origin.x += node.bounds.x + dx;
            glyph.origin.y += node.bounds.y + dy;
        }
        out.commands.emplace_back(std::move(run));
    }
}

void EmitCrossSlide(const RenderNode &node, const TextVisual &text, const ShapedText &old_shaped,
                    contracts::ResourceId fallback_font, double old_dy, double new_dy,
                    contracts::Color old_color, contracts::Color new_color,
                    contracts::DisplayList &out)
{
    EmitShiftedRuns(node, old_shaped, text.font_size, fallback_font, old_color, 0.0, old_dy, out);
    EmitShiftedRuns(node, text.shaped, text.font_size, fallback_font, new_color, 0.0, new_dy, out);
}

bool TryEmitNumericRoll(const RenderNode &node, const TextVisual &text,
                        const TextTransitionData &data, contracts::ResourceId fallback_font,
                        double t_alpha, double old_dy, double new_dy, contracts::Color old_color,
                        contracts::Color new_color, contracts::DisplayList &out)
{
    const ShapedText &old_shaped = *data.old_shaped;
    const ShapedText &new_shaped = text.shaped;
    if (old_shaped.runs.size() != 1U || new_shaped.runs.size() != 1U) {
        return false;
    }

    const auto &old_run = old_shaped.runs.front();
    const auto &new_run = new_shaped.runs.front();
    const auto old_font = old_run.font ? old_run.font : fallback_font;
    const auto new_font = new_run.font ? new_run.font : fallback_font;
    if (old_font != new_font || !HasSimpleAscendingClusters(old_run, data.old_text.size()) ||
        !HasSimpleAscendingClusters(new_run, data.new_text.size())) {
        return false;
    }

    const std::size_t old_n = old_run.glyphs.size();
    const std::size_t new_n = new_run.glyphs.size();
    const double old_offset_x =
        (old_n < new_n) ? std::max(0.0, new_shaped.width - old_shaped.width) : 0.0;

    auto static_cmd = MakeGlyphRun(new_font, text.color, text.font_size, std::min(old_n, new_n));
    auto old_cmd = MakeGlyphRun(old_font, old_color, text.font_size, old_n);
    auto new_cmd = MakeGlyphRun(new_font, new_color, text.font_size, new_n);

    // Match glyphs right-to-left so least-significant numeric columns stay aligned.
    const std::size_t common = std::min(old_n, new_n);
    for (std::size_t i = 0; i < old_n - common; ++i) {
        auto g = old_run.glyphs[i];
        g.origin.x += node.bounds.x + old_offset_x;
        g.origin.y += node.bounds.y + old_dy;
        old_cmd.glyphs.push_back(g);
    }
    for (std::size_t i = 0; i < new_n - common; ++i) {
        auto g = new_run.glyphs[i];
        g.origin.x += node.bounds.x;
        g.origin.y += node.bounds.y + new_dy;
        new_cmd.glyphs.push_back(g);
    }
    for (std::size_t k = 0; k < common; ++k) {
        const std::size_t oi = (old_n - common) + k;
        const std::size_t ni = (new_n - common) + k;
        const auto old_slice = ClusterSlice(data.old_text, old_run, oi);
        const auto new_slice = ClusterSlice(data.new_text, new_run, ni);
        if (old_slice == new_slice) {
            auto g = new_run.glyphs[ni];
            const double from_x = old_run.glyphs[oi].origin.x + old_offset_x;
            g.origin.x = node.bounds.x + std::lerp(from_x, g.origin.x, t_alpha);
            g.origin.y += node.bounds.y;
            static_cmd.glyphs.push_back(g);
        } else {
            auto og = old_run.glyphs[oi];
            og.origin.x += node.bounds.x + old_offset_x;
            og.origin.y += node.bounds.y + old_dy;
            old_cmd.glyphs.push_back(og);

            auto ng = new_run.glyphs[ni];
            ng.origin.x += node.bounds.x;
            ng.origin.y += node.bounds.y + new_dy;
            new_cmd.glyphs.push_back(ng);
        }
    }

    if (!static_cmd.glyphs.empty() && static_cmd.color.a > 0U) {
        out.commands.emplace_back(std::move(static_cmd));
    }
    if (!old_cmd.glyphs.empty() && old_cmd.color.a > 0U) {
        out.commands.emplace_back(std::move(old_cmd));
    }
    if (!new_cmd.glyphs.empty() && new_cmd.color.a > 0U) {
        out.commands.emplace_back(std::move(new_cmd));
    }
    return true;
}

} // namespace

void EmitTransitionTextVisual(const RenderNode &node, const TextVisual &text,
                              contracts::ResourceId font, contracts::DisplayList &out)
{
    if (node.bounds.width <= 0.0 || node.bounds.height <= 0.0) {
        return;
    }
    const auto &data = text.transition.data;
    if (!data || !data->old_shaped || data->old_shaped->Empty()) {
        EmitShiftedRuns(node, text.shaped, text.font_size, font, text.color, 0.0, 0.0, out);
        return;
    }

    const double progress =
        std::isfinite(text.transition.progress) ? text.transition.progress : 1.0;
    const double t_alpha = std::clamp(progress, 0.0, 1.0);
    const double slide_dist = std::max(4.0, std::min(node.bounds.height, text.font_size * 0.95));
    const double old_dy = -progress * slide_dist;
    const double new_dy = (1.0 - progress) * slide_dist;
    const auto old_color = ScaleAlpha(text.color, 1.0 - t_alpha);
    const auto new_color = ScaleAlpha(text.color, t_alpha);

    out.commands.emplace_back(contracts::PushClipRect{node.bounds});
    if (data->mode != contracts::TextMotion::NumericRoll ||
        !TryEmitNumericRoll(node, text, *data, font, t_alpha, old_dy, new_dy, old_color, new_color,
                            out)) {
        EmitCrossSlide(node, text, *data->old_shaped, font, old_dy, new_dy, old_color, new_color,
                       out);
    }
    out.commands.emplace_back(contracts::PopClip{});
}

} // namespace prism::runtime
