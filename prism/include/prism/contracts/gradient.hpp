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

using GradientColorResolver = std::function<std::optional<Color>(std::string_view token)>;

void ValidateGradient(const Gradient &gradient);

// Parses linear(...), radial(...), or sweep(...) gradient expressions.
// Supports #RRGGBB / #RRGGBBAA hex colors and optional @token resolution.
std::optional<Gradient> ParseGradientSpec(std::string_view text,
                                          const GradientColorResolver &resolver = {});

} // namespace prism::contracts
