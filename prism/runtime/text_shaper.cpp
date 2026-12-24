#include "prism/runtime/text_shaper.hpp"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <hb-ft.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::runtime {

namespace {

struct FcPatternDeleter {
    void operator()(FcPattern *pat) const noexcept
    {
        if (pat) {
            FcPatternDestroy(pat);
        }
    }
};

struct FcCharSetDeleter {
    void operator()(FcCharSet *cs) const noexcept
    {
        if (cs) {
            FcCharSetDestroy(cs);
        }
    }
};

struct FcConfigDeleter {
    void operator()(FcConfig *cfg) const noexcept
    {
        if (cfg) {
            FcConfigDestroy(cfg);
        }
    }
};

using FcPatternPtr = std::unique_ptr<FcPattern, FcPatternDeleter>;
using FcCharSetPtr = std::unique_ptr<FcCharSet, FcCharSetDeleter>;
using FcConfigPtr = std::unique_ptr<FcConfig, FcConfigDeleter>;

struct FontFaceEntry {
    contracts::ResourceId id{};
    std::string path;
    int face_index{0};
    FT_Face ft_face{nullptr};
    hb_font_t *hb_font{nullptr};
    double configured_size{0.0};
};

struct ResolvedFile {
    std::string path;
    int face_index{0};
};

enum class LogicalFamily : std::uint8_t {
    Custom = 0,
    Sans,
    Serif,
    Mono,
    Cjk,
    Emoji,
};

LogicalFamily ParseLogicalFamily(std::string_view raw) noexcept
{
    if (raw.empty()) {
        return LogicalFamily::Sans;
    }

    std::string lower;
    lower.reserve(raw.size());
    for (const unsigned char ch : raw) {
        lower.push_back(static_cast<char>(std::tolower(ch)));
    }

    static constexpr std::array<std::pair<std::string_view, LogicalFamily>, 9> kAliases = {{
        {"sans", LogicalFamily::Sans},
        {"sans-serif", LogicalFamily::Sans},
        {"ui", LogicalFamily::Sans},
        {"system", LogicalFamily::Sans},
        {"serif", LogicalFamily::Serif},
        {"mono", LogicalFamily::Mono},
        {"monospace", LogicalFamily::Mono},
        {"cjk", LogicalFamily::Cjk},
        {"emoji", LogicalFamily::Emoji},
    }};
    for (const auto &[name, kind] : kAliases) {
        if (lower == name) {
            return kind;
        }
    }
    return LogicalFamily::Custom;
}

const char *FontconfigAliasFor(LogicalFamily family) noexcept
{
    switch (family) {
    case LogicalFamily::Sans:
        return "sans-serif";
    case LogicalFamily::Serif:
        return "serif";
    case LogicalFamily::Mono:
        return "monospace";
    case LogicalFamily::Cjk:
        return "sans-serif";
    case LogicalFamily::Emoji:
        return "emoji";
    case LogicalFamily::Custom:
        return "sans-serif";
    }
    return "sans-serif";
}

int WeightToFc(contracts::FontWeight weight) noexcept
{
    switch (weight) {
    case contracts::FontWeight::Thin:
        return FC_WEIGHT_THIN;
    case contracts::FontWeight::Light:
        return FC_WEIGHT_LIGHT;
    case contracts::FontWeight::Regular:
        return FC_WEIGHT_REGULAR;
    case contracts::FontWeight::Medium:
        return FC_WEIGHT_MEDIUM;
    case contracts::FontWeight::SemiBold:
        return FC_WEIGHT_SEMIBOLD;
    case contracts::FontWeight::Bold:
        return FC_WEIGHT_BOLD;
    case contracts::FontWeight::Black:
        return FC_WEIGHT_BLACK;
    }
    return FC_WEIGHT_REGULAR;
}

int SlantToFc(contracts::FontSlant slant) noexcept
{
    switch (slant) {
    case contracts::FontSlant::Normal:
        return FC_SLANT_ROMAN;
    case contracts::FontSlant::Italic:
        return FC_SLANT_ITALIC;
    case contracts::FontSlant::Oblique:
        return FC_SLANT_OBLIQUE;
    }
    return FC_SLANT_ROMAN;
}

bool DecodeUtf8Next(std::string_view text, std::size_t &offset, std::uint32_t &out_cp) noexcept
{
    if (offset >= text.size()) {
        return false;
    }

    const unsigned char lead = static_cast<unsigned char>(text[offset]);
    if (lead < 0x80U) {
        out_cp = lead;
        ++offset;
        return true;
    }

    std::size_t len = 1U;
    std::uint32_t cp = 0xFFFDU;
    if ((lead & 0xE0U) == 0xC0U && offset + 1U < text.size()) {
        len = 2U;
        cp = (static_cast<std::uint32_t>(lead & 0x1FU) << 6U) |
             static_cast<std::uint32_t>(static_cast<unsigned char>(text[offset + 1U]) & 0x3FU);
    } else if ((lead & 0xF0U) == 0xE0U && offset + 2U < text.size()) {
        len = 3U;
        cp = (static_cast<std::uint32_t>(lead & 0x0FU) << 12U) |
             (static_cast<std::uint32_t>(static_cast<unsigned char>(text[offset + 1U]) & 0x3FU)
              << 6U) |
             static_cast<std::uint32_t>(static_cast<unsigned char>(text[offset + 2U]) & 0x3FU);
    } else if ((lead & 0xF8U) == 0xF0U && offset + 3U < text.size()) {
        len = 4U;
        cp = (static_cast<std::uint32_t>(lead & 0x07U) << 18U) |
             (static_cast<std::uint32_t>(static_cast<unsigned char>(text[offset + 1U]) & 0x3FU)
              << 12U) |
             (static_cast<std::uint32_t>(static_cast<unsigned char>(text[offset + 2U]) & 0x3FU)
              << 6U) |
             static_cast<std::uint32_t>(static_cast<unsigned char>(text[offset + 3U]) & 0x3FU);
    }

    offset += len;
    out_cp = cp;
    return true;
}

bool IsControlOrSpace(std::uint32_t cp) noexcept
{
    return cp <= 0x20U || cp == 0x7FU;
}

double ComputeOpticalBaseline(FT_Face face, double raw_ascent, double raw_descent) noexcept
{
    if (!face || !face->size || raw_ascent <= 0.0) {
        return raw_ascent;
    }

    const auto *os2 = static_cast<const TT_OS2 *>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
    if (!os2 || os2->version < 2U || os2->sCapHeight <= 0) {
        return raw_ascent;
    }

    const FT_Fixed y_scale = face->size->metrics.y_scale;
    const double cap_height = static_cast<double>(FT_MulFix(os2->sCapHeight, y_scale)) / 64.0;
    if (!std::isfinite(cap_height) || cap_height <= 0.0 || cap_height > raw_ascent) {
        return raw_ascent;
    }

    const double typo_ascent =
        os2->sTypoAscender > 0 ? static_cast<double>(FT_MulFix(os2->sTypoAscender, y_scale)) / 64.0
                               : cap_height;
    const double min_baseline = std::max(cap_height, typo_ascent);
    if (min_baseline > raw_ascent) {
        return raw_ascent;
    }

    const double line_height = raw_ascent + raw_descent;
    const double ideal_baseline = (line_height + cap_height) / 2.0;
    return std::clamp(ideal_baseline, min_baseline, raw_ascent);
}

bool MatchWithFontconfig(FcConfig *cfg, const contracts::FontSpec &spec, std::uint32_t codepoint,
                         ResolvedFile &out)
{
    if (!cfg) {
        return false;
    }

    FcPatternPtr pat(FcPatternCreate());
    if (!pat) {
        return false;
    }

    const LogicalFamily logical = ParseLogicalFamily(spec.family);
    const char *query =
        logical == LogicalFamily::Custom ? spec.family.c_str() : FontconfigAliasFor(logical);
    FcPatternAddString(pat.get(), FC_FAMILY, reinterpret_cast<const FcChar8 *>(query));
    FcPatternAddInteger(pat.get(), FC_WEIGHT, WeightToFc(spec.weight));
    FcPatternAddInteger(pat.get(), FC_SLANT, SlantToFc(spec.slant));

    if (codepoint != 0U) {
        FcCharSetPtr cs(FcCharSetCreate());
        if (cs) {
            FcCharSetAddChar(cs.get(), codepoint);
            FcPatternAddCharSet(pat.get(), FC_CHARSET, cs.get());
        }
    } else if (logical == LogicalFamily::Cjk) {
        FcCharSetPtr cs(FcCharSetCreate());
        if (cs) {
            FcCharSetAddChar(cs.get(), 0x4E2DU);
            FcPatternAddCharSet(pat.get(), FC_CHARSET, cs.get());
        }
    }

    FcConfigSubstitute(cfg, pat.get(), FcMatchPattern);
    FcDefaultSubstitute(pat.get());

    FcResult result = FcResultNoMatch;
    FcPatternPtr matched(FcFontMatch(cfg, pat.get(), &result));
    if (!matched) {
        return false;
    }

    FcChar8 *raw_file = nullptr;
    if (FcPatternGetString(matched.get(), FC_FILE, 0, &raw_file) != FcResultMatch || !raw_file) {
        return false;
    }

    int index = 0;
    FcPatternGetInteger(matched.get(), FC_INDEX, 0, &index);
    out.path = reinterpret_cast<const char *>(raw_file);
    out.face_index = index;
    return !out.path.empty();
}

} // namespace

struct TextShaper::Impl {
    FT_Library freetype{nullptr};
    FcConfigPtr fontconfig;
    hb_buffer_t *hb_buffer{nullptr};
    std::unordered_map<std::uint64_t, FontFaceEntry> fonts;
    std::map<std::pair<std::string, int>, contracts::ResourceId> by_file;
    std::map<std::tuple<std::string, std::uint16_t, std::uint8_t>, contracts::ResourceId>
        spec_cache;
    std::unordered_map<std::uint64_t, contracts::ResourceId> fallback_cache;
    std::vector<contracts::RegisteredFontDesc> registered_order;
    std::vector<contracts::RegisteredFontDesc> pending_fonts;
    std::string default_font_path;
    int default_font_face_index{0};
    std::uint64_t next_font_id{2};

    ~Impl()
    {
        if (hb_buffer) {
            hb_buffer_destroy(hb_buffer);
        }
        for (auto &[id, entry] : fonts) {
            if (entry.hb_font) {
                hb_font_destroy(entry.hb_font);
            }
            if (entry.ft_face) {
                FT_Done_Face(entry.ft_face);
            }
        }
        if (freetype) {
            FT_Done_FreeType(freetype);
        }
    }

    bool EnsureFaceSize(FontFaceEntry &entry, double size) noexcept
    {
        if (!entry.ft_face || !entry.hb_font) {
            return false;
        }
        if (std::abs(entry.configured_size - size) < 1e-4) {
            return true;
        }
        if (FT_Set_Char_Size(entry.ft_face, 0, static_cast<FT_F26Dot6>(std::lround(size * 64.0)), 0,
                             0) != 0) {
            return false;
        }
        hb_ft_font_changed(entry.hb_font);
        entry.configured_size = size;
        return true;
    }

    contracts::ResourceId LoadOrFindFile(const std::string &path, int face_index,
                                         contracts::ResourceId preferred_id = {})
    {
        if (path.empty() || !freetype) {
            return {};
        }

        const auto file_key = std::make_pair(path, face_index);
        if (const auto existing = by_file.find(file_key); existing != by_file.end()) {
            return existing->second;
        }

        const contracts::ResourceId id =
            preferred_id ? preferred_id : contracts::ResourceId{next_font_id++};
        if (fonts.contains(id.value)) {
            return {};
        }

        FT_Face face = nullptr;
        if (FT_New_Face(freetype, path.c_str(), face_index, &face) != 0 || !face) {
            return {};
        }
        hb_font_t *hb = hb_ft_font_create_referenced(face);
        if (!hb) {
            FT_Done_Face(face);
            return {};
        }

        if (id.value >= next_font_id) {
            next_font_id = id.value + 1U;
        }
        fonts.emplace(id.value, FontFaceEntry{id, path, face_index, face, hb, 0.0});
        by_file.emplace(file_key, id);
        const contracts::RegisteredFontDesc desc{id, path, face_index};
        registered_order.push_back(desc);
        pending_fonts.push_back(desc);
        return id;
    }

    contracts::ResourceId ResolveFallbackForCodepoint(contracts::ResourceId primary_id,
                                                      const contracts::FontSpec &spec,
                                                      std::uint32_t codepoint)
    {
        const auto primary_it = fonts.find(primary_id.value);
        if (primary_it == fonts.end() || !primary_it->second.ft_face) {
            return primary_id;
        }
        if (IsControlOrSpace(codepoint) ||
            FT_Get_Char_Index(primary_it->second.ft_face, codepoint) != 0U) {
            return primary_id;
        }

        const std::uint64_t cache_key =
            (primary_id.value << 24U) | static_cast<std::uint64_t>(codepoint & 0x1FFFFFU);
        if (const auto cached = fallback_cache.find(cache_key); cached != fallback_cache.end()) {
            return cached->second;
        }

        contracts::ResourceId resolved = primary_id;
        ResolvedFile matched{};
        if (MatchWithFontconfig(fontconfig.get(), spec, codepoint, matched)) {
            if (const auto loaded = LoadOrFindFile(matched.path, matched.face_index)) {
                const auto loaded_it = fonts.find(loaded.value);
                if (loaded_it != fonts.end() && loaded_it->second.ft_face &&
                    FT_Get_Char_Index(loaded_it->second.ft_face, codepoint) != 0U) {
                    resolved = loaded;
                }
            }
        }
        fallback_cache.emplace(cache_key, resolved);
        return resolved;
    }

    struct FontSpan {
        contracts::ResourceId font{};
        std::size_t begin{0};
        std::size_t end{0};
    };

    hb_buffer_t *EnsureHbBuffer() noexcept
    {
        if (!hb_buffer) {
            hb_buffer = hb_buffer_create();
        }
        return hb_buffer;
    }

    std::vector<FontSpan> SplitFontSpans(contracts::ResourceId primary,
                                         const contracts::FontSpec &spec, std::string_view text)
    {
        std::vector<FontSpan> spans;
        std::size_t offset = 0;
        while (offset < text.size()) {
            const std::size_t cp_start = offset;
            std::uint32_t cp = 0;
            if (!DecodeUtf8Next(text, offset, cp)) {
                break;
            }
            const auto chosen = ResolveFallbackForCodepoint(primary, spec, cp);
            if (!spans.empty() && spans.back().font == chosen) {
                spans.back().end = offset;
            } else {
                spans.push_back({chosen, cp_start, offset});
            }
        }
        return spans;
    }

    ShapedGlyphRun ShapeSpan(FontFaceEntry &face, std::string_view slice, double baseline_y,
                             double letter_spacing, double &cursor_x, std::size_t base_cluster = 0,
                             bool tabular_figures = false)
    {
        hb_buffer_t *buffer = EnsureHbBuffer();
        hb_buffer_reset(buffer);
        hb_buffer_add_utf8(buffer, slice.data(), static_cast<int>(slice.size()), 0,
                           static_cast<int>(slice.size()));
        hb_buffer_guess_segment_properties(buffer);
        if (tabular_figures) {
            const hb_feature_t tnum{HB_TAG('t', 'n', 'u', 'm'), 1U, 0U, ~0U};
            hb_shape(face.hb_font, buffer, &tnum, 1U);
        } else {
            hb_shape(face.hb_font, buffer, nullptr, 0U);
        }

        unsigned count = 0;
        auto *infos = hb_buffer_get_glyph_infos(buffer, &count);
        auto *positions = hb_buffer_get_glyph_positions(buffer, &count);

        ShapedGlyphRun run;
        run.font = face.id;
        run.glyphs.reserve(count);
        run.clusters.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            run.glyphs.push_back({infos[i].codepoint,
                                  {cursor_x + positions[i].x_offset / 64.0,
                                   baseline_y - positions[i].y_offset / 64.0}});
            run.clusters.push_back(static_cast<std::uint32_t>(base_cluster + infos[i].cluster));
            cursor_x += positions[i].x_advance / 64.0 + letter_spacing;
        }
        return run;
    }
};

TextShaper::TextShaper(std::string default_font_path) : impl_(std::make_unique<Impl>())
{
    if (FT_Init_FreeType(&impl_->freetype) != 0) {
        return;
    }
    impl_->fontconfig.reset(FcInitLoadConfigAndFonts());

    int face_index = 0;
    if (default_font_path.empty()) {
        if (const char *env_font = std::getenv("PRISM_FONT_PATH"); env_font && *env_font) {
            default_font_path = env_font;
        } else {
            ResolvedFile resolved{};
            if (MatchWithFontconfig(impl_->fontconfig.get(), {}, 0U, resolved)) {
                default_font_path = std::move(resolved.path);
                face_index = resolved.face_index;
            }
        }
    }

    if (!default_font_path.empty() && RegisterFont(default_font_, default_font_path, face_index)) {
        impl_->default_font_path = default_font_path;
        impl_->default_font_face_index = face_index;
    }
}

TextShaper::~TextShaper() = default;

bool TextShaper::Ready() const
{
    return impl_->fonts.contains(default_font_.value);
}

bool TextShaper::RegisterFont(contracts::ResourceId id, const std::string &path, int face_index)
{
    if (!id || !impl_->freetype || path.empty() || impl_->fonts.contains(id.value)) {
        return false;
    }
    const auto loaded = impl_->LoadOrFindFile(path, face_index, id);
    if (loaded == id && id == default_font_ && impl_->default_font_path.empty()) {
        impl_->default_font_path = path;
        impl_->default_font_face_index = face_index;
    }
    return loaded == id;
}

contracts::ResourceId TextShaper::ResolveFont(const contracts::FontSpec &spec,
                                              std::uint32_t codepoint)
{
    if (codepoint != 0U) {
        const auto primary = ResolveFont(spec, 0U);
        return impl_->ResolveFallbackForCodepoint(primary ? primary : default_font_, spec,
                                                  codepoint);
    }

    if (spec.family.empty() && spec.weight == contracts::FontWeight::Regular &&
        spec.slant == contracts::FontSlant::Normal && Ready()) {
        return default_font_;
    }

    const auto key = std::make_tuple(spec.family, static_cast<std::uint16_t>(spec.weight),
                                     static_cast<std::uint8_t>(spec.slant));
    if (const auto cached = impl_->spec_cache.find(key); cached != impl_->spec_cache.end()) {
        return cached->second;
    }

    contracts::ResourceId resolved = default_font_;
    ResolvedFile matched{};
    if (MatchWithFontconfig(impl_->fontconfig.get(), spec, 0U, matched)) {
        if (const auto loaded = impl_->LoadOrFindFile(matched.path, matched.face_index)) {
            resolved = loaded;
        }
    }
    impl_->spec_cache.emplace(key, resolved);
    return resolved;
}

ShapedText TextShaper::Shape(std::string_view text, double size)
{
    contracts::FontSpec spec{};
    spec.size = size;
    return Shape(text, spec);
}

ShapedText TextShaper::Shape(std::string_view text, const contracts::FontSpec &spec)
{
    const auto primary = ResolveFont(spec, 0U);
    if (!primary || !std::isfinite(spec.size) || spec.size <= 0.0 || spec.size > 512.0) {
        return {};
    }

    const auto primary_it = impl_->fonts.find(primary.value);
    if (primary_it == impl_->fonts.end() || !impl_->EnsureFaceSize(primary_it->second, spec.size)) {
        return {};
    }

    const double raw_ascent = primary_it->second.ft_face->size->metrics.ascender / 64.0;
    const double raw_descent = -primary_it->second.ft_face->size->metrics.descender / 64.0;
    const double base_ascent =
        ComputeOpticalBaseline(primary_it->second.ft_face, raw_ascent, raw_descent);
    const double base_descent = std::max(0.0, (raw_ascent + raw_descent) - base_ascent);

    ShapedText result;
    result.ascent = base_ascent;
    result.height = base_ascent + base_descent;
    if (text.empty()) {
        return result;
    }

    const auto spans = impl_->SplitFontSpans(primary, spec, text);
    double cursor_x = 0.0;
    double max_ascent = base_ascent;
    double max_descent = base_descent;

    for (const auto &span : spans) {
        auto face_it = impl_->fonts.find(span.font.value);
        if (face_it == impl_->fonts.end() || !impl_->EnsureFaceSize(face_it->second, spec.size)) {
            continue;
        }

        const double span_raw_ascent = face_it->second.ft_face->size->metrics.ascender / 64.0;
        const double span_raw_descent = -face_it->second.ft_face->size->metrics.descender / 64.0;
        const double run_ascent =
            ComputeOpticalBaseline(face_it->second.ft_face, span_raw_ascent, span_raw_descent);
        const double run_descent = std::max(0.0, (span_raw_ascent + span_raw_descent) - run_ascent);
        max_ascent = std::max(max_ascent, run_ascent);
        max_descent = std::max(max_descent, run_descent);

        ShapedGlyphRun run = impl_->ShapeSpan(
            face_it->second, text.substr(span.begin, span.end - span.begin), base_ascent,
            spec.letter_spacing, cursor_x, span.begin, spec.tabular_figures);
        if (!run.glyphs.empty()) {
            result.runs.push_back(std::move(run));
        }
    }

    const double ascent_delta = max_ascent - base_ascent;
    if (ascent_delta > 1e-6) {
        for (auto &run : result.runs) {
            for (auto &glyph : run.glyphs) {
                glyph.origin.y += ascent_delta;
            }
        }
    }

    result.width = std::max(0.0, cursor_x);
    result.ascent = max_ascent;
    result.height = max_ascent + max_descent;
    return result;
}

ShapedText TextShaper::Shape(contracts::ResourceId id, std::string_view text, double size)
{
    auto entry = impl_->fonts.find(id.value);
    if (entry == impl_->fonts.end() || !std::isfinite(size) || size <= 0.0 || size > 512.0 ||
        !impl_->EnsureFaceSize(entry->second, size)) {
        return {};
    }

    const double raw_ascent = entry->second.ft_face->size->metrics.ascender / 64.0;
    const double raw_descent = -entry->second.ft_face->size->metrics.descender / 64.0;
    const double ascent = ComputeOpticalBaseline(entry->second.ft_face, raw_ascent, raw_descent);
    const double descent = std::max(0.0, (raw_ascent + raw_descent) - ascent);
    double cursor_x = 0.0;

    ShapedText result;
    if (!text.empty()) {
        ShapedGlyphRun run = impl_->ShapeSpan(entry->second, text, ascent, 0.0, cursor_x);
        if (!run.glyphs.empty()) {
            result.runs.push_back(std::move(run));
        }
    }

    result.width = std::max(0.0, cursor_x);
    result.ascent = ascent;
    result.height = ascent + descent;
    return result;
}

std::vector<contracts::RegisteredFontDesc> TextShaper::TakePendingFonts()
{
    std::vector<contracts::RegisteredFontDesc> out;
    out.swap(impl_->pending_fonts);
    return out;
}

std::vector<contracts::RegisteredFontDesc> TextShaper::RegisteredFonts() const
{
    return impl_->registered_order;
}

const std::string &TextShaper::DefaultFontPath() const noexcept
{
    return impl_->default_font_path;
}

int TextShaper::DefaultFontFaceIndex() const noexcept
{
    return impl_->default_font_face_index;
}

} // namespace prism::runtime
