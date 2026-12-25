#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::contracts {

struct Color;

enum class GradientKind : std::uint8_t { Linear = 0, Radial = 1, Sweep = 2 };

struct GradientStop {
    double offset{0.0}; // Monotonic in [0.0, 1.0].
    std::uint8_t r{0};
    std::uint8_t g{0};
    std::uint8_t b{0};
    std::uint8_t a{255};
    constexpr bool operator==(const GradientStop &) const noexcept = default;
};

struct Gradient {
    GradientKind kind{GradientKind::Linear};
    double angle_deg{90.0}; // Linear direction or sweep start angle in degrees.
    std::vector<GradientStop> stops;
    bool operator==(const Gradient &) const noexcept = default;
};

struct GradientStopTemplate {
    double offset{0.0}; // Monotonic in [0.0, 1.0].
    std::uint8_t r{0};
    std::uint8_t g{0};
    std::uint8_t b{0};
    std::uint8_t a{255};
    std::string theme_token; // Empty for literal RGBA; non-empty resolves @theme_token.
    bool operator==(const GradientStopTemplate &) const = default;
};

struct GradientTemplate {
    GradientKind kind{GradientKind::Linear};
    double angle_deg{90.0};
    std::vector<GradientStopTemplate> stops;
    bool uses_theme_token{false};
    bool operator==(const GradientTemplate &) const = default;
};

using GradientColorResolver = std::function<std::optional<Color>(std::string_view token)>;

void ValidateGradient(const Gradient &gradient);
void ValidateGradientTemplate(const GradientTemplate &tmpl);

// Compile-time parser: parses linear(...), radial(...), or sweep(...) once into a
// structured template with normalized monotonic stop offsets and parsed hex colors.
std::optional<GradientTemplate> ParseGradientTemplate(std::string_view text);

// Runtime evaluator: O(stops) color resolution with zero lexical or float parsing.
std::optional<Gradient> ResolveGradientTemplate(const GradientTemplate &tmpl,
                                                const GradientColorResolver &resolver = {});

// Convenience front-end helper (compilers/themes): ParseGradientTemplate + ResolveGradientTemplate.
std::optional<Gradient> ParseGradientSpec(std::string_view text,
                                          const GradientColorResolver &resolver = {});

} // namespace prism::contracts
