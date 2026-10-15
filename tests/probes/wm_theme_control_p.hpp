#pragma once

#include "prism/contracts/theme.hpp"
#include "prism/runtime/dsl_source.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>

namespace prism::tests::wm_theme_control {

struct MotionReceipt {
    std::string id;
    std::uint32_t task_open_ms{}, task_close_ms{};
    bool task_geometry{};
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(MotionReceipt, id, task_open_ms, task_close_ms, task_geometry)

struct ThemeReceipt {
    std::string protocol{"wm-theme-control"}, theme_id, color_scheme, theme_payload_sha256;
    std::uint64_t generation{}, session{};
    int wm_pid{};
    bool applied{};
    MotionReceipt motion;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThemeReceipt, protocol, theme_id, color_scheme,
                                   theme_payload_sha256, generation, session, wm_pid, applied,
                                   motion)

inline std::string PayloadDigest(const contracts::ThemeSnapshot &theme)
{
    const auto bytes = contracts::EncodeTheme(theme);
    return runtime::DigestHex(
        runtime::DigestContent({reinterpret_cast<const char *>(bytes.data()), bytes.size()}));
}

inline void CheckReceipt(const ThemeReceipt &receipt)
{
    if (receipt.protocol != "wm-theme-control" || receipt.theme_id != "square" ||
        receipt.color_scheme != "light" || receipt.generation != 1 || !receipt.session ||
        receipt.wm_pid <= 0 || !receipt.applied || receipt.motion.id != "prism" ||
        receipt.motion.task_open_ms != 180 || receipt.motion.task_close_ms != 140 ||
        !receipt.motion.task_geometry) {
        throw std::runtime_error("Controlled WM theme receipt lacks Square Light task motion");
    }
    runtime::ParseDigestHex(receipt.theme_payload_sha256);
}

inline ThemeReceipt ReadReceipt()
{
    const char *name = std::getenv("PRISM_TEST_WM_THEME_RECEIPT");
    if (!name || !*name) {
        throw std::runtime_error("Controlled WM theme receipt path is missing");
    }
    const std::filesystem::path path(name);
    if (!path.is_absolute() || !std::filesystem::is_regular_file(path) ||
        std::filesystem::file_size(path) > 4096) {
        throw std::runtime_error("Controlled WM theme receipt is not a bounded regular file");
    }
    std::ifstream stream(path);
    auto receipt = nlohmann::json::parse(stream).get<ThemeReceipt>();
    CheckReceipt(receipt);
    return receipt;
}

inline void VerifyTheme(const contracts::ThemeSnapshot &theme)
{
    const auto receipt = ReadReceipt();
    if (theme.id != receipt.theme_id || theme.color_scheme != receipt.color_scheme ||
        theme.generation != receipt.generation ||
        PayloadDigest(theme) != receipt.theme_payload_sha256) {
        throw std::runtime_error("Client and controlled WM compiled theme payloads differ");
    }
}

} // namespace prism::tests::wm_theme_control
