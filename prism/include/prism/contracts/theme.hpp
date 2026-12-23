#pragma once
#include "prism/contracts/display_list.hpp"
#include "prism/contracts/motion.hpp"
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::contracts {
inline constexpr std::size_t kMaxThemePayload = 262144;
inline constexpr std::size_t kMaxThemeTokens = 2048;
inline constexpr std::size_t kMaxThemeMaterials = 64;

enum class ThemePolarity : std::uint8_t { Dark = 0, Light = 1 };
enum class ThemeContrast : std::uint8_t { Normal = 0, High = 1 };

struct ThemeNumber {
    std::string name;
    double value{};
    bool operator==(const ThemeNumber &) const = default;
};

struct ThemeColor {
    std::string name;
    Color value{};
    bool operator==(const ThemeColor &) const = default;
};

struct ThemeString {
    std::string name;
    std::string value;
    bool operator==(const ThemeString &) const = default;
};

struct ThemeGradient {
    std::string name;
    Gradient value{};
    bool operator==(const ThemeGradient &) const = default;
};

enum class ThemeInputShape : std::uint8_t { Visible, Bounds };

struct ThemeMaterial {
    std::string name;
    Color tint{};
    double radius{}, backdrop_blur{}, border_width{};
    Color border{};
    double shadow_blur{}, shadow_y{};
    Color shadow{};
    double inner_shadow_blur{}, inner_shadow_y{};
    Color inner_shadow{};
    ThemeInputShape input_shape{ThemeInputShape::Bounds};
    double shadow_spread{};
    ShadowStyle shadow_style{ShadowStyle::Normal};
    double ambient_shadow_blur{}, ambient_shadow_y{}, ambient_shadow_spread{};
    Color ambient_shadow{};
    bool operator==(const ThemeMaterial &) const = default;
};

struct ThemeDecoration {
    bool enabled{true};
    double radius{}, border_width{};
    Color border{};
    double shadow_blur{}, shadow_y{};
    Color shadow{};
    bool operator==(const ThemeDecoration &) const = default;
};

// A resolved value object. It contains no DSL syntax, widget tree or backend handles.
// Token and material vectors are strictly sorted by name for O(log N) lookup.
struct ThemeSnapshot {
    std::uint32_t schema_version{5};
    std::uint64_t generation{};
    std::string id, name;
    std::vector<ThemeNumber> numbers;
    std::vector<ThemeColor> colors;
    std::vector<ThemeString> strings;
    std::vector<ThemeGradient> gradients;
    std::vector<ThemeMaterial> materials;
    ThemeDecoration normal, focused, fullscreen;
    std::string color_scheme{"dark"};
    ThemePolarity polarity{ThemePolarity::Dark};
    ThemeContrast contrast{ThemeContrast::Normal};
    std::string icon_theme{"prism-default"};
    MotionSet motion;
    bool operator==(const ThemeSnapshot &) const = default;
};

bool IsPaletteIdentifier(std::string_view) noexcept;
std::optional<double> ThemeNumberValue(const ThemeSnapshot &, std::string_view);
std::optional<Color> ThemeColorValue(const ThemeSnapshot &, std::string_view);
std::optional<std::string_view> ThemeStringValue(const ThemeSnapshot &, std::string_view);
std::optional<Gradient> ThemeGradientValue(const ThemeSnapshot &, std::string_view);
const ThemeMaterial *FindThemeMaterial(const ThemeSnapshot &, std::string_view);
// Throws invalid_argument before any state mutation on an invalid or oversized snapshot.
// Validates appearance independently of MotionSet preparation and wire schema.
void ValidateThemeAppearance(const ThemeSnapshot &);
void ValidateTheme(const ThemeSnapshot &);
std::vector<std::uint8_t> EncodeTheme(const ThemeSnapshot &);
ThemeSnapshot DecodeTheme(std::span<const std::uint8_t>);

// Empty id, color_scheme and motion_id query; any nonempty selector updates that axis.
// motion_id == "theme" clears an active motion override and follows the theme's motion pack.
struct ThemeRequest {
    std::uint64_t request{};
    std::string id;
    std::string color_scheme{};
    std::string motion_id{};
};
// Received by clients after the WM and every participating host have acknowledged installation.
enum class ThemeStatus : std::uint8_t { Current, Applied, Rejected };

struct ThemeEvent {
    std::uint64_t request{}, generation{};
    ThemeStatus status{ThemeStatus::Current};
    std::string id, name, detail;
    std::string color_scheme{"dark"};
    std::string motion_id{};
    std::string motion_override{};
};

struct ThemeApplied {
    std::uint64_t generation{};
    bool success{};
    std::string detail;
};

std::vector<std::uint8_t> EncodeThemeRequest(const ThemeRequest &);
ThemeRequest DecodeThemeRequest(std::span<const std::uint8_t>);
std::vector<std::uint8_t> EncodeThemeEvent(const ThemeEvent &);
ThemeEvent DecodeThemeEvent(std::span<const std::uint8_t>);
std::vector<std::uint8_t> EncodeThemeApplied(const ThemeApplied &);
ThemeApplied DecodeThemeApplied(std::span<const std::uint8_t>);
} // namespace prism::contracts
