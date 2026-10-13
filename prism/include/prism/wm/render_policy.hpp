#pragma once

#include <optional>
#include <string_view>

namespace prism::wm {
enum class ScanoutPolicy { Auto, Compose };

struct WlrServerConfig {
    ScanoutPolicy scanout{ScanoutPolicy::Auto};
};

inline std::optional<ScanoutPolicy> ParseScanoutPolicy(std::string_view value)
{
    if (value == "auto") {
        return ScanoutPolicy::Auto;
    }
    if (value == "compose") {
        return ScanoutPolicy::Compose;
    }
    return std::nullopt;
}

inline std::string_view ScanoutPolicyName(ScanoutPolicy policy)
{
    switch (policy) {
    case ScanoutPolicy::Auto:
        return "auto";
    case ScanoutPolicy::Compose:
        return "compose";
    }
    return "invalid";
}
} // namespace prism::wm
