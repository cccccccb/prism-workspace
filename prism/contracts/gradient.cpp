#include "prism/contracts/gradient.hpp"
#include "prism/contracts/display_list.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <stdexcept>

namespace prism::contracts {
namespace {

constexpr std::size_t kMinGradientStops = 2U;
constexpr std::size_t kMaxGradientStops = 8U;

struct KindEntry {
    std::string_view prefix;
    GradientKind kind;
    bool accepts_angle;
};

constexpr std::array<KindEntry, 3> kGradientKinds = {{
    {"linear(", GradientKind::Linear, true},
    {"radial(", GradientKind::Radial, false},
    {"sweep(", GradientKind::Sweep, true},
}};

std::string_view Trim(std::string_view text) noexcept
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

bool ParseDouble(std::string_view text, double &out) noexcept
{
    if (text.empty()) {
        return false;
    }
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc{} && ptr == text.data() + text.size() && std::isfinite(out);
}

int HexDigit(char ch) noexcept
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

std::optional<Color> ParseHexColor(std::string_view text) noexcept
{
    if (text.empty() || text.front() != '#' || (text.size() != 7U && text.size() != 9U)) {
        return std::nullopt;
    }
    auto byte_at = [text](std::size_t idx) -> int {
        const int hi = HexDigit(text[idx]);
        const int lo = HexDigit(text[idx + 1]);
        return (hi < 0 || lo < 0) ? -1 : (hi << 4) | lo;
    };
    const int r = byte_at(1);
    const int g = byte_at(3);
    const int b = byte_at(5);
    const int a = text.size() == 9U ? byte_at(7) : 255;
    if (r < 0 || g < 0 || b < 0 || a < 0) {
        return std::nullopt;
    }
    return Color{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g),
                 static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(a)};
}

std::optional<double> ParseAngleArg(std::string_view arg) noexcept
{
    arg = Trim(arg);
    if (arg.ends_with("deg")) {
        arg.remove_suffix(3);
        double value = 0.0;
        if (ParseDouble(Trim(arg), value) && std::abs(value) <= 36000.0) {
            return value;
        }
    }
    return std::nullopt;
}

std::vector<std::string_view> SplitArgs(std::string_view body)
{
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (start <= body.size()) {
        const std::size_t comma = body.find(',', start);
        const std::string_view slice = (comma == std::string_view::npos)
                                           ? body.substr(start)
                                           : body.substr(start, comma - start);
        parts.push_back(Trim(slice));
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return parts;
}

struct ParsedStop {
    Color color{};
    std::string theme_token;
    std::optional<double> offset;
};

std::optional<ParsedStop> ParseStopTemplateArg(std::string_view arg)
{
    arg = Trim(arg);
    if (arg.empty()) {
        return std::nullopt;
    }

    std::size_t sep = 0;
    while (sep < arg.size() && !std::isspace(static_cast<unsigned char>(arg[sep]))) {
        ++sep;
    }
    const std::string_view color_part = arg.substr(0, sep);

    ParsedStop stop{};
    if (color_part.empty()) {
        return std::nullopt;
    }
    if (color_part.front() == '#') {
        const auto color = ParseHexColor(color_part);
        if (!color) {
            return std::nullopt;
        }
        stop.color = *color;
    } else if (color_part.front() == '@' && color_part.size() > 1U) {
        stop.theme_token = std::string(color_part.substr(1));
    } else {
        return std::nullopt;
    }

    const std::string_view rest = Trim(arg.substr(sep));
    if (!rest.empty()) {
        double value = 0.0;
        if (rest.ends_with('%')) {
            if (!ParseDouble(Trim(rest.substr(0, rest.size() - 1)), value)) {
                return std::nullopt;
            }
            value /= 100.0;
        } else if (!ParseDouble(rest, value)) {
            return std::nullopt;
        }
        if (value < 0.0 || value > 1.0) {
            return std::nullopt;
        }
        stop.offset = value;
    }
    return stop;
}

void FillMissingOffsets(std::vector<ParsedStop> &parsed) noexcept
{
    if (parsed.empty()) {
        return;
    }
    if (!parsed.front().offset) {
        parsed.front().offset = 0.0;
    }
    if (!parsed.back().offset) {
        parsed.back().offset = 1.0;
    }

    std::size_t i = 0;
    while (i < parsed.size()) {
        if (parsed[i].offset) {
            ++i;
            continue;
        }
        std::size_t next = i + 1;
        while (next < parsed.size() && !parsed[next].offset) {
            ++next;
        }
        const double start_val = *parsed[i - 1].offset;
        const double end_val = *parsed[next].offset;
        const std::size_t span = next - (i - 1);
        for (std::size_t k = i; k < next; ++k) {
            const double t = static_cast<double>(k - (i - 1)) / static_cast<double>(span);
            parsed[k].offset = start_val + (end_val - start_val) * t;
        }
        i = next;
    }
}

} // namespace

void ValidateGradient(const Gradient &gradient)
{
    if (gradient.kind > GradientKind::Sweep) {
        throw std::invalid_argument("Unsupported gradient kind");
    }
    if (!std::isfinite(gradient.angle_deg) || std::abs(gradient.angle_deg) > 36000.0) {
        throw std::invalid_argument("Invalid gradient angle");
    }
    if (gradient.stops.size() < kMinGradientStops || gradient.stops.size() > kMaxGradientStops) {
        throw std::invalid_argument("Gradient requires between 2 and 8 stops");
    }
    double prev = -1.0;
    for (const auto &stop : gradient.stops) {
        if (!std::isfinite(stop.offset) || stop.offset < 0.0 || stop.offset > 1.0 ||
            stop.offset < prev) {
            throw std::invalid_argument("Gradient stop offsets must be monotonic in [0, 1]");
        }
        prev = stop.offset;
    }
}

void ValidateGradientTemplate(const GradientTemplate &tmpl)
{
    if (tmpl.kind > GradientKind::Sweep) {
        throw std::invalid_argument("Unsupported gradient kind");
    }
    if (!std::isfinite(tmpl.angle_deg) || std::abs(tmpl.angle_deg) > 36000.0) {
        throw std::invalid_argument("Invalid gradient angle");
    }
    if (tmpl.stops.size() < kMinGradientStops || tmpl.stops.size() > kMaxGradientStops) {
        throw std::invalid_argument("Gradient requires between 2 and 8 stops");
    }
    double prev = -1.0;
    for (const auto &stop : tmpl.stops) {
        if (!std::isfinite(stop.offset) || stop.offset < 0.0 || stop.offset > 1.0 ||
            stop.offset < prev) {
            throw std::invalid_argument("Gradient stop offsets must be monotonic in [0, 1]");
        }
        prev = stop.offset;
    }
}

std::optional<GradientTemplate> ParseGradientTemplate(std::string_view text)
{
    text = Trim(text);
    if (text.size() < 8U || text.back() != ')') {
        return std::nullopt;
    }

    const KindEntry *matched = nullptr;
    for (const auto &entry : kGradientKinds) {
        if (text.starts_with(entry.prefix)) {
            matched = &entry;
            break;
        }
    }
    if (!matched) {
        return std::nullopt;
    }

    const std::string_view body =
        text.substr(matched->prefix.size(), text.size() - matched->prefix.size() - 1U);
    const auto args = SplitArgs(body);
    if (args.size() < kMinGradientStops) {
        return std::nullopt;
    }

    GradientTemplate out;
    out.kind = matched->kind;
    out.angle_deg = matched->kind == GradientKind::Linear ? 90.0 : 0.0;

    std::size_t stop_start = 0;
    if (matched->accepts_angle) {
        if (const auto angle = ParseAngleArg(args[0])) {
            out.angle_deg = *angle;
            stop_start = 1;
        }
    } else if (args[0] == "center") {
        stop_start = 1;
    }

    const std::size_t stop_count = args.size() - stop_start;
    if (stop_count < kMinGradientStops || stop_count > kMaxGradientStops) {
        return std::nullopt;
    }

    std::vector<ParsedStop> parsed;
    parsed.reserve(stop_count);
    for (std::size_t i = stop_start; i < args.size(); ++i) {
        auto stop = ParseStopTemplateArg(args[i]);
        if (!stop) {
            return std::nullopt;
        }
        parsed.push_back(std::move(*stop));
    }

    FillMissingOffsets(parsed);
    out.stops.reserve(parsed.size());
    double prev = -1.0;
    for (auto &item : parsed) {
        if (*item.offset < prev) {
            return std::nullopt;
        }
        prev = *item.offset;
        if (!item.theme_token.empty()) {
            out.uses_theme_token = true;
        }
        out.stops.push_back({*item.offset, item.color.r, item.color.g, item.color.b, item.color.a,
                             std::move(item.theme_token)});
    }
    return out;
}

std::optional<Gradient> ResolveGradientTemplate(const GradientTemplate &tmpl,
                                                const GradientColorResolver &resolver)
{
    if (tmpl.kind > GradientKind::Sweep || !std::isfinite(tmpl.angle_deg) ||
        std::abs(tmpl.angle_deg) > 36000.0 || tmpl.stops.size() < kMinGradientStops ||
        tmpl.stops.size() > kMaxGradientStops) {
        return std::nullopt;
    }

    Gradient out;
    out.kind = tmpl.kind;
    out.angle_deg = tmpl.angle_deg;
    out.stops.reserve(tmpl.stops.size());

    double prev = -1.0;
    for (const auto &stop : tmpl.stops) {
        if (!std::isfinite(stop.offset) || stop.offset < 0.0 || stop.offset > 1.0 ||
            stop.offset < prev) {
            return std::nullopt;
        }
        prev = stop.offset;

        if (!stop.theme_token.empty()) {
            if (!resolver) {
                return std::nullopt;
            }
            const auto resolved = resolver(stop.theme_token);
            if (!resolved) {
                return std::nullopt;
            }
            out.stops.push_back({stop.offset, resolved->r, resolved->g, resolved->b, resolved->a});
        } else {
            out.stops.push_back({stop.offset, stop.r, stop.g, stop.b, stop.a});
        }
    }
    return out;
}

std::optional<Gradient> ParseGradientSpec(std::string_view text,
                                          const GradientColorResolver &resolver)
{
    const auto tmpl = ParseGradientTemplate(text);
    if (!tmpl) {
        return std::nullopt;
    }
    return ResolveGradientTemplate(*tmpl, resolver);
}

} // namespace prism::contracts
