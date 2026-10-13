#include "prism/wm/wm_options.hpp"

#include <charconv>
#include <cstddef>

namespace prism::wm {
namespace {
std::optional<int> PositiveInteger(std::string_view value)
{
    if (value.empty()) {
        return std::nullopt;
    }

    int number{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (error != std::errc{} || end != value.data() + value.size() || number <= 0) {
        return std::nullopt;
    }
    return number;
}
} // namespace

std::optional<WmOptions> ParseWmOptions(std::span<const std::string_view> arguments)
{
    WmOptions options;
    bool control_seen{}, parent_seen{}, scanout_seen{};
    for (std::size_t i = 0; i < arguments.size(); i += 2) {
        if (i + 1 >= arguments.size()) {
            return std::nullopt;
        }
        const auto name = arguments[i];
        const auto value = arguments[i + 1];

        if (name == "--scanout") {
            const auto policy = ParseScanoutPolicy(value);
            if (scanout_seen || !policy) {
                return std::nullopt;
            }
            options.rendering.scanout = *policy;
            scanout_seen = true;
        } else if (name == "--control-fd") {
            const auto number = PositiveInteger(value);
            if (control_seen || !number) {
                return std::nullopt;
            }
            options.control_fd = *number;
            control_seen = true;
        } else if (name == "--parent-pid") {
            const auto number = PositiveInteger(value);
            if (parent_seen || !number) {
                return std::nullopt;
            }
            options.parent_pid = *number;
            parent_seen = true;
        } else {
            return std::nullopt;
        }
    }
    return options;
}
} // namespace prism::wm
