#include "prism/runtime/text_layout.hpp"

#include <unicode/ubidi.h>
#include <unicode/ubrk.h>
#include <unicode/uchar.h>
#include <unicode/utf16.h>
#include <unicode/utf8.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::runtime {

namespace {

constexpr std::size_t kMaxCacheEntries = 512U;
constexpr std::string_view kEllipsisUtf8 = "\xE2\x80\xA6";

struct UBreakDeleter {
    void operator()(UBreakIterator *it) const noexcept
    {
        if (it) {
            ubrk_close(it);
        }
    }
};

struct UBiDiDeleter {
    void operator()(UBiDi *bd) const noexcept
    {
        if (bd) {
            ubidi_close(bd);
        }
    }
};

using UBreakPtr = std::unique_ptr<UBreakIterator, UBreakDeleter>;
using UBiDiPtr = std::unique_ptr<UBiDi, UBiDiDeleter>;

struct Utf16Mapped {
    std::vector<UChar> units;
    std::vector<std::size_t> u16_to_u8;
};

struct ShapedLine {
    std::string_view source;
    ShapedText shaped;
};

Utf16Mapped ConvertUtf8ToUtf16(std::string_view utf8)
{
    Utf16Mapped out;
    out.units.reserve(utf8.size());
    out.u16_to_u8.reserve(utf8.size() + 1U);

    const auto *bytes = reinterpret_cast<const std::uint8_t *>(utf8.data());
    const std::int32_t length = static_cast<std::int32_t>(utf8.size());
    std::int32_t offset = 0;
    while (offset < length) {
        const std::size_t byte_start = static_cast<std::size_t>(offset);
        UChar32 cp = 0;
        U8_NEXT(bytes, offset, length, cp);
        if (cp < 0) {
            cp = 0xFFFD;
        }
        if (cp <= 0xFFFF) {
            out.units.push_back(static_cast<UChar>(cp));
            out.u16_to_u8.push_back(byte_start);
        } else {
            out.units.push_back(U16_LEAD(cp));
            out.u16_to_u8.push_back(byte_start);
            out.units.push_back(U16_TRAIL(cp));
            out.u16_to_u8.push_back(byte_start);
        }
    }
    out.u16_to_u8.push_back(utf8.size());
    return out;
}

std::vector<std::size_t> CollectBreakOffsets(std::string_view utf8, UBreakIteratorType type)
{
    std::vector<std::size_t> offsets;
    if (utf8.empty()) {
        return offsets;
    }

    const Utf16Mapped mapped = ConvertUtf8ToUtf16(utf8);
    UErrorCode err = U_ZERO_ERROR;
    UBreakPtr iter(ubrk_open(type, "", mapped.units.data(),
                             static_cast<std::int32_t>(mapped.units.size()), &err));
    if (U_FAILURE(err) || !iter) {
        offsets.push_back(utf8.size());
        return offsets;
    }

    std::size_t prev = 0;
    for (std::int32_t pos = ubrk_next(iter.get()); pos != UBRK_DONE; pos = ubrk_next(iter.get())) {
        const auto idx = static_cast<std::size_t>(pos);
        if (idx >= mapped.u16_to_u8.size()) {
            continue;
        }
        const std::size_t byte_pos = mapped.u16_to_u8[idx];
        if (byte_pos > prev) {
            offsets.push_back(byte_pos);
            prev = byte_pos;
        }
    }
    if (offsets.empty() || offsets.back() != utf8.size()) {
        offsets.push_back(utf8.size());
    }
    return offsets;
}

bool NeedsBiDiReordering(std::string_view utf8) noexcept
{
    const auto *bytes = reinterpret_cast<const std::uint8_t *>(utf8.data());
    const std::int32_t length = static_cast<std::int32_t>(utf8.size());
    std::int32_t offset = 0;
    while (offset < length) {
        if (bytes[offset] < 0x80U) {
            ++offset;
            continue;
        }
        UChar32 cp = 0;
        U8_NEXT(bytes, offset, length, cp);
        if (cp < 0x0590) {
            continue;
        }
        const UCharDirection dir = u_charDirection(cp);
        if (dir == U_RIGHT_TO_LEFT || dir == U_RIGHT_TO_LEFT_ARABIC ||
            dir == U_RIGHT_TO_LEFT_EMBEDDING || dir == U_RIGHT_TO_LEFT_OVERRIDE ||
            dir == U_RIGHT_TO_LEFT_ISOLATE) {
            return true;
        }
    }
    return false;
}

void ValidateShapedMetrics(const ShapedText &shaped)
{
    if (!std::isfinite(shaped.width) || !std::isfinite(shaped.height) || shaped.width < 0.0 ||
        shaped.height < 0.0) {
        throw std::invalid_argument("Invalid line shaping metrics");
    }
}

ShapedText ShapeVisualLine(std::string_view line, const contracts::FontSpec &font,
                           const ShapeText &shaper)
{
    if (line.empty() || !NeedsBiDiReordering(line)) {
        auto shaped = shaper(line, font);
        ValidateShapedMetrics(shaped);
        return shaped;
    }

    const Utf16Mapped mapped = ConvertUtf8ToUtf16(line);
    UErrorCode err = U_ZERO_ERROR;
    UBiDiPtr bidi(ubidi_open());
    if (!bidi) {
        auto shaped = shaper(line, font);
        ValidateShapedMetrics(shaped);
        return shaped;
    }

    ubidi_setPara(bidi.get(), mapped.units.data(), static_cast<std::int32_t>(mapped.units.size()),
                  UBIDI_DEFAULT_LTR, nullptr, &err);
    const std::int32_t run_count = U_SUCCESS(err) ? ubidi_countRuns(bidi.get(), &err) : 0;
    if (U_FAILURE(err) || run_count <= 1) {
        auto shaped = shaper(line, font);
        ValidateShapedMetrics(shaped);
        return shaped;
    }

    ShapedText combined;
    double cursor_x = 0.0;
    for (std::int32_t i = 0; i < run_count; ++i) {
        std::int32_t logical_start = 0;
        std::int32_t logical_len = 0;
        (void)ubidi_getVisualRun(bidi.get(), i, &logical_start, &logical_len);
        const auto start_u16 = static_cast<std::size_t>(std::max<std::int32_t>(0, logical_start));
        const auto end_u16 =
            std::min(mapped.units.size(),
                     start_u16 + static_cast<std::size_t>(std::max<std::int32_t>(0, logical_len)));
        const std::size_t byte_begin = mapped.u16_to_u8[start_u16];
        const std::size_t byte_end = mapped.u16_to_u8[end_u16];
        if (byte_end <= byte_begin) {
            continue;
        }
        auto piece = shaper(line.substr(byte_begin, byte_end - byte_begin), font);
        ValidateShapedMetrics(piece);
        combined.AppendTranslated(piece, cursor_x, 0.0);
        cursor_x += piece.width;
        combined.height = std::max(combined.height, piece.height);
        combined.ascent = std::max(combined.ascent, piece.ascent);
    }
    combined.width = cursor_x;
    return combined;
}

std::string_view TrimTrailingSpaces(std::string_view text) noexcept
{
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1U);
    }
    return text;
}

std::size_t SkipLeadingSpaces(std::string_view text, std::size_t offset) noexcept
{
    while (offset < text.size() && (text[offset] == ' ' || text[offset] == '\t')) {
        ++offset;
    }
    return offset;
}

std::size_t BinarySearchFit(std::string_view slice, const std::vector<std::size_t> &breaks,
                            std::size_t lo_idx, std::size_t hi_idx, std::size_t base_offset,
                            double max_width, const contracts::FontSpec &font,
                            const ShapeText &shaper, ShapedText &best_shaped)
{
    std::size_t best_idx = lo_idx;
    bool have_best = false;
    std::size_t lo = lo_idx;
    std::size_t hi = hi_idx;
    while (lo <= hi) {
        const std::size_t mid = lo + (hi - lo) / 2U;
        const std::size_t candidate_end = breaks[mid];
        const auto candidate =
            TrimTrailingSpaces(slice.substr(base_offset, candidate_end - base_offset));
        ShapedText measured = ShapeVisualLine(candidate, font, shaper);
        if (measured.width <= max_width + 1e-3) {
            best_idx = mid;
            best_shaped = std::move(measured);
            have_best = true;
            lo = mid + 1U;
        } else {
            if (mid == 0U) {
                break;
            }
            hi = mid - 1U;
        }
    }
    return have_best ? best_idx : breaks.size();
}

void BreakLongTokenByGrapheme(std::string_view para, std::size_t cursor, std::size_t token_end,
                              double max_width, const contracts::FontSpec &font,
                              const ShapeText &shaper, std::size_t &out_end, ShapedText &out_shaped)
{
    const std::string_view token = para.substr(cursor, token_end - cursor);
    const auto graphemes = CollectBreakOffsets(token, UBRK_CHARACTER);
    if (graphemes.empty()) {
        out_end = token_end;
        out_shaped = ShapeVisualLine(token, font, shaper);
        return;
    }

    ShapedText fitted;
    const std::size_t fit_idx = BinarySearchFit(token, graphemes, 0U, graphemes.size() - 1U, 0U,
                                                max_width, font, shaper, fitted);
    if (fit_idx < graphemes.size()) {
        out_end = cursor + graphemes[fit_idx];
        out_shaped = std::move(fitted);
    } else {
        out_end = cursor + graphemes[0];
        out_shaped = ShapeVisualLine(token.substr(0U, graphemes[0]), font, shaper);
    }
}

void PackParagraphLines(std::string_view para, const contracts::FontSpec &font,
                        const contracts::ParagraphStyle &style, const ShapeText &shaper,
                        std::vector<ShapedLine> &out, bool &truncated)
{
    const bool unbounded = style.wrap == contracts::TextWrap::None || style.max_width <= 0.0;
    if (unbounded || para.empty()) {
        if (style.max_lines > 0U && out.size() >= style.max_lines) {
            truncated = true;
            return;
        }
        auto shaped = ShapeVisualLine(para, font, shaper);
        if (style.max_width > 0.0 && style.ellipsis && shaped.width > style.max_width + 1e-3) {
            truncated = true;
        }
        out.push_back({para, std::move(shaped)});
        return;
    }

    // Fast path: entire paragraph fits on a single line without ICU break scanning.
    ShapedText whole = ShapeVisualLine(para, font, shaper);
    if (whole.width <= style.max_width + 1e-3) {
        if (style.max_lines > 0U && out.size() >= style.max_lines) {
            truncated = true;
            return;
        }
        out.push_back({para, std::move(whole)});
        return;
    }

    const UBreakIteratorType break_type =
        style.wrap == contracts::TextWrap::Anywhere ? UBRK_CHARACTER : UBRK_LINE;
    const auto breaks = CollectBreakOffsets(para, break_type);

    std::size_t cursor = 0U;
    std::size_t break_cursor = 0U;
    while (cursor < para.size()) {
        if (style.max_lines > 0U && out.size() >= style.max_lines) {
            truncated = true;
            return;
        }

        while (break_cursor < breaks.size() && breaks[break_cursor] <= cursor) {
            ++break_cursor;
        }
        if (break_cursor >= breaks.size()) {
            break;
        }

        ShapedText fitted;
        const std::size_t fit_idx = BinarySearchFit(para, breaks, break_cursor, breaks.size() - 1U,
                                                    cursor, style.max_width, font, shaper, fitted);

        std::size_t line_end = cursor;
        if (fit_idx < breaks.size()) {
            line_end = breaks[fit_idx];
        } else if (style.wrap == contracts::TextWrap::Word) {
            BreakLongTokenByGrapheme(para, cursor, breaks[break_cursor], style.max_width, font,
                                     shaper, line_end, fitted);
        } else {
            line_end = breaks[break_cursor];
            fitted = ShapeVisualLine(para.substr(cursor, line_end - cursor), font, shaper);
        }

        const auto trimmed = TrimTrailingSpaces(para.substr(cursor, line_end - cursor));
        out.push_back({trimmed, std::move(fitted)});

        cursor = line_end;
        if (cursor < para.size() && style.wrap == contracts::TextWrap::Word) {
            cursor = SkipLeadingSpaces(para, cursor);
        }
    }
}

void TruncateLastLineWithEllipsis(ShapedLine &last, const contracts::FontSpec &font,
                                  double max_width, const ShapeText &shaper)
{
    if (max_width <= 0.0) {
        return;
    }

    const auto graphemes = CollectBreakOffsets(last.source, UBRK_CHARACTER);
    std::size_t best_cut = 0U;
    ShapedText best_shaped;
    bool found = false;

    if (!graphemes.empty()) {
        std::size_t lo = 0U;
        std::size_t hi = graphemes.size() - 1U;
        while (lo <= hi) {
            const std::size_t mid = lo + (hi - lo) / 2U;
            const auto prefix = TrimTrailingSpaces(last.source.substr(0U, graphemes[mid]));
            std::string candidate;
            candidate.reserve(prefix.size() + kEllipsisUtf8.size());
            candidate.append(prefix);
            candidate.append(kEllipsisUtf8);
            ShapedText measured = ShapeVisualLine(candidate, font, shaper);
            if (measured.width <= max_width + 1e-3) {
                best_cut = graphemes[mid];
                best_shaped = std::move(measured);
                found = true;
                lo = mid + 1U;
            } else {
                if (mid == 0U) {
                    break;
                }
                hi = mid - 1U;
            }
        }
    }

    (void)best_cut;
    if (found) {
        last.shaped = std::move(best_shaped);
    } else {
        last.shaped = ShapeVisualLine(kEllipsisUtf8, font, shaper);
    }
}

double HorizontalAlignOffset(contracts::TextAlign align, double box_width,
                             double line_width) noexcept
{
    switch (align) {
    case contracts::TextAlign::Center:
        return std::max(0.0, (box_width - line_width) / 2.0);
    case contracts::TextAlign::End:
        return std::max(0.0, box_width - line_width);
    case contracts::TextAlign::Start:
        return 0.0;
    }
    return 0.0;
}

TextLayoutResult AssembleLines(std::vector<ShapedLine> &lines,
                               const contracts::ParagraphStyle &style, bool truncated)
{
    double max_line_width = 0.0;
    for (const auto &line : lines) {
        max_line_width = std::max(max_line_width, line.shaped.width);
    }
    const double align_width = style.max_width > 0.0 ? style.max_width : max_line_width;

    TextLayoutResult out;
    out.line_count = static_cast<std::uint32_t>(lines.size());
    out.truncated = truncated;

    for (const auto &line : lines) {
        const double line_h = std::max(style.line_height, line.shaped.height);
        const double dx = HorizontalAlignOffset(style.align, align_width, line.shaped.width);
        const double dy = out.shaped.height + (line_h - line.shaped.height) / 2.0;
        out.shaped.AppendTranslated(line.shaped, dx, dy);
        if (out.shaped.ascent == 0.0 && line.shaped.ascent > 0.0) {
            out.shaped.ascent = line.shaped.ascent;
        }
        out.shaped.width = std::max(out.shaped.width, line.shaped.width);
        out.shaped.height += line_h;
    }
    if (style.align != contracts::TextAlign::Start && style.max_width > 0.0) {
        out.shaped.width = std::max(out.shaped.width, align_width);
    }
    return out;
}

std::int64_t QuantizeQuarterPx(double value) noexcept
{
    if (!std::isfinite(value) || value <= 0.0) {
        return 0;
    }
    return static_cast<std::int64_t>(std::llround(value * 4.0));
}

struct LayoutCacheKey {
    std::string text;
    std::string family;
    std::uint16_t weight{400};
    std::uint8_t slant{0};
    std::int64_t size_q{0};
    std::int64_t spacing_q{0};
    std::int64_t max_width_q{0};
    std::int64_t line_height_q{0};
    std::uint8_t align{0};
    std::uint8_t wrap{0};
    std::uint32_t max_lines{0};
    bool ellipsis{false};
    bool tabular_figures{false};

    bool operator==(const LayoutCacheKey &) const = default;
};

struct LayoutCacheKeyHash {
    static void Combine(std::size_t &seed, std::size_t value) noexcept
    {
        seed ^= value + 0x9E3779B97F4A7C15ULL + (seed << 6U) + (seed >> 2U);
    }

    std::size_t operator()(const LayoutCacheKey &k) const noexcept
    {
        std::size_t h = std::hash<std::string>{}(k.text);
        Combine(h, std::hash<std::string>{}(k.family));
        Combine(h, k.weight);
        Combine(h, k.slant);
        Combine(h, static_cast<std::size_t>(k.size_q));
        Combine(h, static_cast<std::size_t>(k.spacing_q));
        Combine(h, static_cast<std::size_t>(k.max_width_q));
        Combine(h, static_cast<std::size_t>(k.line_height_q));
        Combine(h, (static_cast<std::size_t>(k.align) << 8U) | k.wrap);
        Combine(h, (static_cast<std::size_t>(k.max_lines) << 2U) | (k.ellipsis ? 2U : 0U) |
                       (k.tabular_figures ? 1U : 0U));
        return h;
    }
};

LayoutCacheKey MakeCacheKey(std::string_view text, const contracts::FontSpec &font,
                            const contracts::ParagraphStyle &style)
{
    return {std::string(text),
            font.family,
            static_cast<std::uint16_t>(font.weight),
            static_cast<std::uint8_t>(font.slant),
            QuantizeQuarterPx(font.size),
            static_cast<std::int64_t>(std::llround(font.letter_spacing * 16.0)),
            QuantizeQuarterPx(style.max_width),
            QuantizeQuarterPx(style.line_height),
            static_cast<std::uint8_t>(style.align),
            static_cast<std::uint8_t>(style.wrap),
            style.max_lines,
            style.ellipsis,
            font.tabular_figures};
}

} // namespace

class TextLayoutCache {
public:
    bool Lookup(const LayoutCacheKey &key, TextLayoutResult &out)
    {
        std::lock_guard<std::mutex> lock(mu_);
        const auto it = index_.find(key);
        if (it == index_.end()) {
            return false;
        }
        entries_.splice(entries_.begin(), entries_, it->second);
        out = it->second->value;
        return true;
    }

    void Store(LayoutCacheKey key, const TextLayoutResult &value)
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (const auto it = index_.find(key); it != index_.end()) {
            it->second->value = value;
            entries_.splice(entries_.begin(), entries_, it->second);
            return;
        }
        if (entries_.size() >= kMaxCacheEntries) {
            index_.erase(entries_.back().key);
            entries_.pop_back();
        }
        entries_.push_front({std::move(key), value});
        index_.emplace(entries_.front().key, entries_.begin());
    }

    std::size_t Size() const noexcept
    {
        std::lock_guard<std::mutex> lock(mu_);
        return entries_.size();
    }

private:
    struct Entry {
        LayoutCacheKey key;
        TextLayoutResult value;
    };

    mutable std::mutex mu_;
    std::list<Entry> entries_;
    std::unordered_map<LayoutCacheKey, std::list<Entry>::iterator, LayoutCacheKeyHash> index_;
};

std::shared_ptr<TextLayoutCache> CreateTextLayoutCache()
{
    return std::make_shared<TextLayoutCache>();
}

TextLayoutResult TextLayoutEngine::Layout(std::string_view text, const contracts::FontSpec &font,
                                          const contracts::ParagraphStyle &paragraph,
                                          const ShapeText &shaper)
{
    if (!shaper) {
        return {};
    }

    TextLayoutCache *cache = shaper.Cache();
    LayoutCacheKey key;
    if (cache) {
        key = MakeCacheKey(text, font, paragraph);
        TextLayoutResult cached;
        if (cache->Lookup(key, cached)) {
            return cached;
        }
    }

    std::vector<ShapedLine> lines;
    bool truncated = false;
    std::size_t start = 0U;
    for (;;) {
        const std::size_t end = text.find_first_of("\r\n", start);
        const std::string_view para =
            text.substr(start, end == std::string_view::npos ? end : end - start);
        PackParagraphLines(para, font, paragraph, shaper, lines, truncated);

        if (end == std::string_view::npos) {
            break;
        }
        if (paragraph.max_lines > 0U && lines.size() >= paragraph.max_lines) {
            truncated = true;
            break;
        }
        start = end + 1U;
        if (text[end] == '\r' && start < text.size() && text[start] == '\n') {
            ++start;
        }
    }

    if (truncated && paragraph.ellipsis && !lines.empty() && paragraph.max_width > 0.0) {
        TruncateLastLineWithEllipsis(lines.back(), font, paragraph.max_width, shaper);
    }

    TextLayoutResult result = AssembleLines(lines, paragraph, truncated);
    if (cache) {
        cache->Store(std::move(key), result);
    }
    return result;
}

std::size_t TextLayoutEngine::CacheSize(const ShapeText &shaper) noexcept
{
    return shaper.Cache() ? shaper.Cache()->Size() : 0U;
}

} // namespace prism::runtime
