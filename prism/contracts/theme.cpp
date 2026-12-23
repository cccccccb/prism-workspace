#include "prism/contracts/theme.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <set>
#include <stdexcept>

namespace prism::contracts {
namespace {
constexpr std::uint32_t kCurrentThemeSchemaVersion = 5;

void Check(bool ok, const char *message)
{
    if (!ok) {
        throw std::invalid_argument(message);
    }
}

bool Identifier(std::string_view s) noexcept
{
    if (s.empty() || s.size() > 64) {
        return false;
    }
    for (auto c : s) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

bool Utf8(std::string_view s) noexcept
{
    for (std::size_t at = 0; at < s.size();) {
        auto c = static_cast<unsigned char>(s[at++]);
        if (!c) {
            return false;
        }
        if (c < 128) {
            continue;
        }
        unsigned n{};
        std::uint32_t cp{}, min{};
        if ((c & 0xe0) == 0xc0) {
            n = 1;
            cp = c & 31;
            min = 128;
        } else if ((c & 0xf0) == 0xe0) {
            n = 2;
            cp = c & 15;
            min = 2048;
        } else if ((c & 0xf8) == 0xf0) {
            n = 3;
            cp = c & 7;
            min = 65536;
        } else {
            return false;
        }
        if (n > s.size() - at) {
            return false;
        }
        while (n--) {
            c = static_cast<unsigned char>(s[at++]);
            if ((c & 0xc0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (c & 63);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

void Range(double v, double lo, double hi)
{
    Check(std::isfinite(v) && v >= lo && v <= hi, "Theme number outside supported range");
}

void Decoration(const ThemeDecoration &d)
{
    Range(d.radius, 0, 256);
    Range(d.border_width, 0, 32);
    Range(d.shadow_blur, 0, 128);
    Range(d.shadow_y, -128, 128);
}

template <typename Entry>
const Entry *FindSortedEntry(const std::vector<Entry> &entries, std::string_view name) noexcept
{
    const auto it =
        std::lower_bound(entries.begin(), entries.end(), name,
                         [](const Entry &entry, std::string_view key) { return entry.name < key; });
    if (it != entries.end() && it->name == name) {
        return &(*it);
    }
    return nullptr;
}

template <typename Entry>
void CheckSortedOrder(const std::vector<Entry> &entries, const char *message)
{
    for (std::size_t i = 1; i < entries.size(); ++i) {
        Check(entries[i - 1].name < entries[i].name, message);
    }
}

struct Writer {
    std::vector<std::uint8_t> bytes;

    void U(std::uint64_t v, unsigned n)
    {
        for (unsigned i = n; i; --i) {
            bytes.push_back(v >> ((i - 1) * 8));
        }
    }

    void Number(double v)
    {
        U(std::bit_cast<std::uint64_t>(v), 8);
    }

    void Text(std::string_view s)
    {
        Check(s.size() <= 2048 && Utf8(s), "Invalid theme text");
        U(s.size(), 2);
        bytes.insert(bytes.end(), s.begin(), s.end());
    }

    void ColorValue(Color c)
    {
        U(c.r, 1);
        U(c.g, 1);
        U(c.b, 1);
        U(c.a, 1);
    }

    void Deco(const ThemeDecoration &d)
    {
        U(d.enabled, 1);
        Number(d.radius);
        Number(d.border_width);
        ColorValue(d.border);
        Number(d.shadow_blur);
        Number(d.shadow_y);
        ColorValue(d.shadow);
    }
};

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t at{};

    std::uint64_t U(unsigned n)
    {
        Check(n <= bytes.size() - at, "Short theme payload");
        std::uint64_t v = 0;
        while (n--) {
            v = (v << 8) | bytes[at++];
        }
        return v;
    }

    double Number()
    {
        return std::bit_cast<double>(U(8));
    }

    bool Bool()
    {
        auto v = U(1);
        Check(v <= 1, "Invalid theme Boolean");
        return v;
    }

    std::string Text()
    {
        auto n = U(2);
        Check(n <= 2048 && n <= bytes.size() - at, "Invalid theme text size");
        std::string s(reinterpret_cast<const char *>(bytes.data() + at), n);
        at += n;
        Check(Utf8(s), "Invalid theme UTF-8");
        return s;
    }

    Color ColorValue()
    {
        Color c;
        c.r = U(1);
        c.g = U(1);
        c.b = U(1);
        c.a = U(1);
        return c;
    }

    ThemeDecoration Deco()
    {
        ThemeDecoration d;
        d.enabled = Bool();
        d.radius = Number();
        d.border_width = Number();
        d.border = ColorValue();
        d.shadow_blur = Number();
        d.shadow_y = Number();
        d.shadow = ColorValue();
        return d;
    }

    void Done()
    {
        Check(at == bytes.size(), "Trailing theme payload");
    }
};

void CheckRequest(const ThemeRequest &r)
{
    Check(r.request && (r.id.empty() || Identifier(r.id)) &&
              (r.color_scheme.empty() || IsPaletteIdentifier(r.color_scheme)),
          "Invalid theme request");
}

void CheckEvent(const ThemeEvent &e)
{
    Check(e.generation && Identifier(e.id) && !e.name.empty() && e.name.size() <= 256 &&
              Utf8(e.name) && static_cast<unsigned>(e.status) <= 2 &&
              IsPaletteIdentifier(e.color_scheme),
          "Invalid theme event");
    Check(e.detail.size() <= 2048 && Utf8(e.detail), "Invalid theme detail");
}

void SchemeExtension(Writer &w, std::string_view scheme)
{
    w.U(1, 1);
    w.Text(scheme);
}

std::string SchemeExtension(Reader &r)
{
    Check(r.U(1) == 1, "Unsupported theme selector extension");
    return r.Text();
}

void EncodeMaterial(Writer &w, const ThemeMaterial &m)
{
    w.Text(m.name);
    w.ColorValue(m.tint);
    w.Number(m.radius);
    w.Number(m.backdrop_blur);
    w.Number(m.border_width);
    w.ColorValue(m.border);
    w.Number(m.shadow_blur);
    w.Number(m.shadow_y);
    w.ColorValue(m.shadow);
    w.Number(m.inner_shadow_blur);
    w.Number(m.inner_shadow_y);
    w.ColorValue(m.inner_shadow);
    w.U(static_cast<unsigned>(m.input_shape), 1);
    w.Number(m.shadow_spread);
    w.U(static_cast<unsigned>(m.shadow_style), 1);
    w.Number(m.ambient_shadow_blur);
    w.Number(m.ambient_shadow_y);
    w.Number(m.ambient_shadow_spread);
    w.ColorValue(m.ambient_shadow);
}

ThemeMaterial DecodeMaterial(Reader &r)
{
    ThemeMaterial m;
    m.name = r.Text();
    m.tint = r.ColorValue();
    m.radius = r.Number();
    m.backdrop_blur = r.Number();
    m.border_width = r.Number();
    m.border = r.ColorValue();
    m.shadow_blur = r.Number();
    m.shadow_y = r.Number();
    m.shadow = r.ColorValue();
    m.inner_shadow_blur = r.Number();
    m.inner_shadow_y = r.Number();
    m.inner_shadow = r.ColorValue();
    m.input_shape = static_cast<ThemeInputShape>(r.U(1));
    m.shadow_spread = r.Number();
    m.shadow_style = static_cast<ShadowStyle>(r.U(1));
    m.ambient_shadow_blur = r.Number();
    m.ambient_shadow_y = r.Number();
    m.ambient_shadow_spread = r.Number();
    m.ambient_shadow = r.ColorValue();
    return m;
}

void EncodeMotion(Writer &w, const MotionSet &motion)
{
    w.Text(motion.id);
    w.U(motion.reduced_motion ? 1 : 0, 1);
    w.Number(motion.highlight_phase_speed);

    w.U(motion.transitions.size(), 2);
    for (const auto &entry : motion.transitions) {
        w.Text(entry.name);
        w.U(static_cast<unsigned>(entry.kind), 1);
        w.U(entry.delay_ms, 4);
        if (entry.kind == MotionKind::Duration) {
            w.U(entry.duration_ms, 4);
            w.U(static_cast<unsigned>(entry.easing), 1);
            if (entry.easing == MotionEasing::CubicBezier) {
                w.Number(entry.bezier.x1);
                w.Number(entry.bezier.y1);
                w.Number(entry.bezier.x2);
                w.Number(entry.bezier.y2);
            }
        } else if (entry.kind == MotionKind::Spring) {
            w.Number(entry.response_ms);
            w.Number(entry.damping_ratio);
            w.U(entry.max_duration_ms, 4);
        }
    }

    w.U(motion.choreographies.size(), 2);
    for (const auto &choreo : motion.choreographies) {
        w.Text(choreo.name);
        for (const auto *pose : {&choreo.enter_pose, &choreo.background_pose}) {
            w.Number(pose->translate_x);
            w.Number(pose->translate_y);
            w.Number(pose->scale);
            w.Number(pose->origin_x);
            w.Number(pose->origin_y);
            w.Number(pose->opacity);
        }
        w.U(choreo.projection.has_value() ? 1 : 0, 1);
        if (choreo.projection) {
            w.Number(choreo.projection->rotate_x_degrees);
            w.Number(choreo.projection->distance);
        }
    }
}

MotionSet DecodeMotion(Reader &r)
{
    MotionSet motion;
    motion.id = r.Text();
    const auto reduced = r.U(1);
    Check(reduced <= 1, "Invalid reduced_motion flag");
    motion.reduced_motion = reduced == 1;
    motion.highlight_phase_speed = r.Number();

    auto count = r.U(2);
    Check(count <= kMaxMotionTransitions, "Too many motion transitions");
    motion.transitions.reserve(count);
    while (count--) {
        MotionTransition entry;
        entry.name = r.Text();
        const auto kind_raw = r.U(1);
        Check(kind_raw <= 1, "Invalid motion transition kind");
        entry.kind = static_cast<MotionKind>(kind_raw);
        entry.delay_ms = static_cast<std::uint32_t>(r.U(4));
        if (entry.kind == MotionKind::Duration) {
            entry.duration_ms = static_cast<std::uint32_t>(r.U(4));
            const auto easing_raw = r.U(1);
            Check(easing_raw <= 4, "Invalid motion easing");
            entry.easing = static_cast<MotionEasing>(easing_raw);
            if (entry.easing == MotionEasing::CubicBezier) {
                entry.bezier = {r.Number(), r.Number(), r.Number(), r.Number()};
            }
        } else if (entry.kind == MotionKind::Spring) {
            entry.response_ms = r.Number();
            entry.damping_ratio = r.Number();
            entry.max_duration_ms = static_cast<std::uint32_t>(r.U(4));
        }
        motion.transitions.push_back(std::move(entry));
    }

    auto choreo_count = r.U(2);
    Check(choreo_count <= kMaxMotionChoreographies, "Too many motion choreographies");
    motion.choreographies.reserve(choreo_count);
    while (choreo_count--) {
        MotionChoreography choreo;
        choreo.name = r.Text();
        for (auto *pose : {&choreo.enter_pose, &choreo.background_pose}) {
            pose->translate_x = r.Number();
            pose->translate_y = r.Number();
            pose->scale = r.Number();
            pose->origin_x = r.Number();
            pose->origin_y = r.Number();
            pose->opacity = r.Number();
        }
        const auto has_projection = r.U(1);
        Check(has_projection <= 1, "Invalid choreography projection presence");
        if (has_projection) {
            choreo.projection = MotionProjection3D{r.Number(), r.Number()};
        }
        motion.choreographies.push_back(std::move(choreo));
    }
    return motion;
}
} // namespace

bool IsPaletteIdentifier(std::string_view s) noexcept
{
    if (s.empty() || s.size() > 64) {
        return false;
    }
    const char first = s.front();
    if (!((first >= 'a' && first <= 'z') || (first >= '0' && first <= '9'))) {
        return false;
    }
    for (const char c : s) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

std::optional<double> ThemeNumberValue(const ThemeSnapshot &t, std::string_view n)
{
    if (const auto *entry = FindSortedEntry(t.numbers, n)) {
        return entry->value;
    }
    return std::nullopt;
}

std::optional<Color> ThemeColorValue(const ThemeSnapshot &t, std::string_view n)
{
    if (const auto *entry = FindSortedEntry(t.colors, n)) {
        return entry->value;
    }
    return std::nullopt;
}

std::optional<std::string_view> ThemeStringValue(const ThemeSnapshot &t, std::string_view n)
{
    if (const auto *entry = FindSortedEntry(t.strings, n)) {
        return entry->value;
    }
    return std::nullopt;
}

std::optional<Gradient> ThemeGradientValue(const ThemeSnapshot &t, std::string_view n)
{
    if (const auto *entry = FindSortedEntry(t.gradients, n)) {
        return entry->value;
    }
    return std::nullopt;
}

const ThemeMaterial *FindThemeMaterial(const ThemeSnapshot &t, std::string_view n)
{
    return FindSortedEntry(t.materials, n);
}

void ValidateThemeAppearance(const ThemeSnapshot &t)
{
    Check(Identifier(t.id) && !t.name.empty() && t.name.size() <= 256 && Utf8(t.name),
          "Invalid theme identity");
    Check(IsPaletteIdentifier(t.color_scheme), "Invalid theme color scheme identifier");
    Check(t.polarity <= ThemePolarity::Light, "Invalid theme polarity");
    Check(t.contrast <= ThemeContrast::High, "Invalid theme contrast");
    Check(Identifier(t.icon_theme), "Invalid icon theme identifier");

    const std::size_t token_count =
        t.numbers.size() + t.colors.size() + t.strings.size() + t.gradients.size();
    Check(token_count <= kMaxThemeTokens && t.materials.size() <= kMaxThemeMaterials,
          "Theme exceeds item limits");

    CheckSortedOrder(t.numbers, "Theme numbers must be sorted and unique");
    CheckSortedOrder(t.colors, "Theme colors must be sorted and unique");
    CheckSortedOrder(t.strings, "Theme strings must be sorted and unique");
    CheckSortedOrder(t.gradients, "Theme gradients must be sorted and unique");
    CheckSortedOrder(t.materials, "Theme materials must be sorted and unique");

    std::set<std::string_view> names;
    for (const auto &v : t.numbers) {
        Check(Identifier(v.name) && names.insert(v.name).second,
              "Duplicate or invalid theme token");
        Range(v.value, -16384, 16384);
    }
    for (const auto &v : t.colors) {
        Check(Identifier(v.name) && names.insert(v.name).second,
              "Duplicate or invalid theme token");
    }
    for (const auto &v : t.strings) {
        Check(Identifier(v.name) && names.insert(v.name).second,
              "Duplicate or invalid theme string token");
        Check(!v.value.empty() && v.value.size() <= 256 && Utf8(v.value),
              "Invalid theme string value");
    }
    for (const auto &v : t.gradients) {
        Check(Identifier(v.name) && names.insert(v.name).second,
              "Duplicate or invalid theme gradient token");
        ValidateGradient(v.value);
    }

    for (const auto &m : t.materials) {
        Check(Identifier(m.name), "Invalid material identifier");
        Range(m.radius, 0, 256);
        Range(m.backdrop_blur, 0, 48);
        Range(m.border_width, 0, 32);
        Range(m.shadow_blur, 0, 128);
        Range(m.shadow_y, -128, 128);
        Range(m.inner_shadow_blur, 0, 128);
        Range(m.inner_shadow_y, -128, 128);
        Check(static_cast<unsigned>(m.input_shape) <= 1, "Invalid material input shape");
        Range(m.shadow_spread, -64, 64);
        Check(m.shadow_style <= ShadowStyle::Outer, "Invalid material shadow style");
        Range(m.ambient_shadow_blur, 0, 128);
        Range(m.ambient_shadow_y, -128, 128);
        Range(m.ambient_shadow_spread, -64, 64);
    }

    Decoration(t.normal);
    Decoration(t.focused);
    Decoration(t.fullscreen);
}

void ValidateTheme(const ThemeSnapshot &t)
{
    Check(t.schema_version == kCurrentThemeSchemaVersion, "Unsupported theme schema version");
    ValidateMotion(t.motion);
    ValidateThemeAppearance(t);
}

std::vector<std::uint8_t> EncodeTheme(const ThemeSnapshot &t)
{
    ValidateTheme(t);
    Writer w;
    w.U(t.schema_version, 4);
    w.U(t.generation, 8);
    w.Text(t.id);
    w.Text(t.name);
    w.Text(t.color_scheme);
    w.U(static_cast<unsigned>(t.polarity), 1);
    w.U(static_cast<unsigned>(t.contrast), 1);
    w.Text(t.icon_theme);

    w.U(t.numbers.size(), 2);
    for (const auto &v : t.numbers) {
        w.Text(v.name);
        w.Number(v.value);
    }
    w.U(t.colors.size(), 2);
    for (const auto &v : t.colors) {
        w.Text(v.name);
        w.ColorValue(v.value);
    }
    w.U(t.strings.size(), 2);
    for (const auto &v : t.strings) {
        w.Text(v.name);
        w.Text(v.value);
    }
    w.U(t.gradients.size(), 2);
    for (const auto &g : t.gradients) {
        w.Text(g.name);
        w.U(static_cast<unsigned>(g.value.kind), 1);
        w.Number(g.value.angle_deg);
        w.U(g.value.stops.size(), 1);
        for (const auto &stop : g.value.stops) {
            w.Number(stop.offset);
            w.ColorValue({stop.r, stop.g, stop.b, stop.a});
        }
    }
    w.U(t.materials.size(), 2);
    for (const auto &m : t.materials) {
        EncodeMaterial(w, m);
    }

    w.Deco(t.normal);
    w.Deco(t.focused);
    w.Deco(t.fullscreen);
    EncodeMotion(w, t.motion);

    Check(w.bytes.size() <= kMaxThemePayload, "Theme payload too large");
    return w.bytes;
}

ThemeSnapshot DecodeTheme(std::span<const std::uint8_t> bytes)
{
    Check(bytes.size() <= kMaxThemePayload, "Theme payload too large");
    Reader r{bytes};
    ThemeSnapshot t;
    t.schema_version = r.U(4);
    Check(t.schema_version == kCurrentThemeSchemaVersion, "Unsupported theme schema version");
    t.generation = r.U(8);
    t.id = r.Text();
    t.name = r.Text();
    t.color_scheme = r.Text();
    t.polarity = static_cast<ThemePolarity>(r.U(1));
    t.contrast = static_cast<ThemeContrast>(r.U(1));
    t.icon_theme = r.Text();

    std::size_t remaining_tokens = kMaxThemeTokens;
    auto n = r.U(2);
    Check(n <= remaining_tokens, "Too many theme numbers");
    remaining_tokens -= n;
    t.numbers.reserve(n);
    while (n--) {
        auto name = r.Text();
        t.numbers.push_back({std::move(name), r.Number()});
    }

    n = r.U(2);
    Check(n <= remaining_tokens, "Too many theme colors");
    remaining_tokens -= n;
    t.colors.reserve(n);
    while (n--) {
        auto name = r.Text();
        t.colors.push_back({std::move(name), r.ColorValue()});
    }

    n = r.U(2);
    Check(n <= remaining_tokens, "Too many theme strings");
    remaining_tokens -= n;
    t.strings.reserve(n);
    while (n--) {
        auto name = r.Text();
        auto val = r.Text();
        t.strings.push_back({std::move(name), std::move(val)});
    }

    n = r.U(2);
    Check(n <= remaining_tokens, "Too many theme gradients");
    t.gradients.reserve(n);
    while (n--) {
        ThemeGradient g;
        g.name = r.Text();
        g.value.kind = static_cast<GradientKind>(r.U(1));
        g.value.angle_deg = r.Number();
        auto scount = r.U(1);
        Check(scount <= 8, "Too many gradient stops");
        g.value.stops.reserve(scount);
        while (scount--) {
            const double off = r.Number();
            const auto col = r.ColorValue();
            g.value.stops.push_back({off, col.r, col.g, col.b, col.a});
        }
        t.gradients.push_back(std::move(g));
    }

    n = r.U(2);
    Check(n <= kMaxThemeMaterials, "Too many theme materials");
    t.materials.reserve(n);
    while (n--) {
        t.materials.push_back(DecodeMaterial(r));
    }

    t.normal = r.Deco();
    t.focused = r.Deco();
    t.fullscreen = r.Deco();
    t.motion = DecodeMotion(r);

    r.Done();
    ValidateTheme(t);
    return t;
}

std::vector<std::uint8_t> EncodeThemeRequest(const ThemeRequest &v)
{
    CheckRequest(v);
    Writer w;
    w.U(v.request, 8);
    w.Text(v.id);
    if (!v.color_scheme.empty()) {
        SchemeExtension(w, v.color_scheme);
    }
    return w.bytes;
}

ThemeRequest DecodeThemeRequest(std::span<const std::uint8_t> b)
{
    Reader r{b};
    ThemeRequest v;
    v.request = r.U(8);
    v.id = r.Text();
    if (r.at < b.size()) {
        v.color_scheme = SchemeExtension(r);
    }
    r.Done();
    CheckRequest(v);
    return v;
}

std::vector<std::uint8_t> EncodeThemeEvent(const ThemeEvent &v)
{
    CheckEvent(v);
    Writer w;
    w.U(v.request, 8);
    w.U(v.generation, 8);
    w.U(static_cast<unsigned>(v.status), 1);
    w.Text(v.id);
    w.Text(v.name);
    w.Text(v.detail);
    if (v.color_scheme != "dark") {
        SchemeExtension(w, v.color_scheme);
    }
    return w.bytes;
}

ThemeEvent DecodeThemeEvent(std::span<const std::uint8_t> b)
{
    Reader r{b};
    ThemeEvent v;
    v.request = r.U(8);
    v.generation = r.U(8);
    v.status = static_cast<ThemeStatus>(r.U(1));
    v.id = r.Text();
    v.name = r.Text();
    v.detail = r.Text();
    if (r.at < b.size()) {
        v.color_scheme = SchemeExtension(r);
    }
    r.Done();
    CheckEvent(v);
    return v;
}

std::vector<std::uint8_t> EncodeThemeApplied(const ThemeApplied &v)
{
    Check(v.generation, "Zero theme generation");
    Writer w;
    w.U(v.generation, 8);
    w.U(v.success, 1);
    w.Text(v.detail);
    return w.bytes;
}

ThemeApplied DecodeThemeApplied(std::span<const std::uint8_t> b)
{
    Reader r{b};
    ThemeApplied v;
    v.generation = r.U(8);
    v.success = r.Bool();
    v.detail = r.Text();
    r.Done();
    EncodeThemeApplied(v);
    return v;
}
} // namespace prism::contracts
