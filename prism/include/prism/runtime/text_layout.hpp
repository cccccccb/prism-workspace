#pragma once

#include "prism/contracts/display_list.hpp"
#include "prism/contracts/font.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace prism::runtime {

// Text shaping belongs to the client. The renderer only receives glyph IDs.
struct ShapedGlyphRun {
    bool operator==(const ShapedGlyphRun &) const = default;
    contracts::ResourceId font{};
    std::vector<contracts::GlyphPlacement> glyphs;
    std::vector<std::uint32_t> clusters;
};

struct ShapedText {
    bool operator==(const ShapedText &) const = default;
    std::vector<ShapedGlyphRun> runs;
    double width{0};
    double height{0};
    double ascent{0};

    bool Empty() const noexcept
    {
        for (const auto &run : runs) {
            if (!run.glyphs.empty()) {
                return false;
            }
        }
        return true;
    }

    void Translate(double dx, double dy) noexcept
    {
        for (auto &run : runs) {
            for (auto &glyph : run.glyphs) {
                glyph.origin.x += dx;
                glyph.origin.y += dy;
            }
        }
    }

    void AppendTranslated(const ShapedText &other, double dx, double dy,
                          std::uint32_t cluster_offset = 0U)
    {
        for (const auto &src_run : other.runs) {
            if (src_run.glyphs.empty()) {
                continue;
            }
            ShapedGlyphRun *dst_run = nullptr;
            if (!runs.empty() && runs.back().font == src_run.font) {
                dst_run = &runs.back();
            } else {
                runs.push_back({src_run.font, {}, {}});
                dst_run = &runs.back();
            }
            const bool copy_clusters = src_run.clusters.size() == src_run.glyphs.size() &&
                                       dst_run->clusters.size() == dst_run->glyphs.size();
            dst_run->glyphs.reserve(dst_run->glyphs.size() + src_run.glyphs.size());
            if (copy_clusters) {
                dst_run->clusters.reserve(dst_run->clusters.size() + src_run.clusters.size());
            } else {
                dst_run->clusters.clear();
            }
            for (std::size_t i = 0; i < src_run.glyphs.size(); ++i) {
                auto glyph = src_run.glyphs[i];
                glyph.origin.x += dx;
                glyph.origin.y += dy;
                dst_run->glyphs.push_back(glyph);
                if (copy_clusters) {
                    dst_run->clusters.push_back(src_run.clusters[i] + cluster_offset);
                }
            }
        }
    }
};

class TextLayoutCache;
std::shared_ptr<TextLayoutCache> CreateTextLayoutCache();

// Value-semantic text shaper handle supporting both full FontSpec shaping and
// legacy (text, size) callables, carrying a per-shaper bounded LRU layout cache.
class ShapeText {
public:
    using SimpleFn = std::function<ShapedText(std::string_view, double)>;
    using SpecFn = std::function<ShapedText(std::string_view, const contracts::FontSpec &)>;

    ShapeText() = default;

    ShapeText(std::nullptr_t) noexcept
    {
    }

    template <typename Fn>
        requires std::invocable<Fn &, std::string_view, double> &&
                     (!std::invocable<Fn &, std::string_view, const contracts::FontSpec &>) &&
                     (!std::same_as<std::remove_cvref_t<Fn>, ShapeText>)
    ShapeText(Fn &&fn) : simple_(std::forward<Fn>(fn)), cache_(CreateTextLayoutCache())
    {
    }

    template <typename Fn>
        requires std::invocable<Fn &, std::string_view, const contracts::FontSpec &> &&
                     (!std::same_as<std::remove_cvref_t<Fn>, ShapeText>)
    ShapeText(Fn &&fn) : spec_(std::forward<Fn>(fn)), cache_(CreateTextLayoutCache())
    {
    }

    explicit operator bool() const noexcept
    {
        return static_cast<bool>(spec_) || static_cast<bool>(simple_);
    }

    ShapedText operator()(std::string_view text, const contracts::FontSpec &spec) const
    {
        if (spec_) {
            return spec_(text, spec);
        }
        if (simple_) {
            return simple_(text, spec.size);
        }
        return {};
    }

    ShapedText operator()(std::string_view text, double size) const
    {
        if (simple_) {
            return simple_(text, size);
        }
        if (spec_) {
            contracts::FontSpec spec{};
            spec.size = size;
            return spec_(text, spec);
        }
        return {};
    }

    TextLayoutCache *Cache() const noexcept
    {
        return cache_.get();
    }

private:
    SpecFn spec_;
    SimpleFn simple_;
    std::shared_ptr<TextLayoutCache> cache_;
};

struct TextLayoutResult {
    ShapedText shaped;
    std::uint32_t line_count{0};
    bool truncated{false};
};

class TextLayoutEngine {
public:
    static TextLayoutResult Layout(std::string_view text, const contracts::FontSpec &font,
                                   const contracts::ParagraphStyle &paragraph,
                                   const ShapeText &shaper);

    static std::size_t CacheSize(const ShapeText &shaper) noexcept;
};

} // namespace prism::runtime
