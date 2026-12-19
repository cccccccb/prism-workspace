#include "prism/capture/capture_contract.hpp"

#include <array>
#include <cstdlib>
#include <unistd.h>

namespace prism::capture {

namespace {

struct OpEntry {
    CaptureOp op;
    std::string_view name;
};

constexpr std::array<OpEntry, 4> kOpTable = {{
    {CaptureOp::Capture, PRISM_CAPTURE_OP_CAPTURE},
    {CaptureOp::Status, PRISM_CAPTURE_OP_STATUS},
    {CaptureOp::McpInvoke, PRISM_CAPTURE_OP_MCP_INVOKE},
    {CaptureOp::McpOverview, PRISM_CAPTURE_OP_MCP_OVERVIEW},
}};

struct DeliveryEntry {
    CaptureDelivery delivery;
    std::string_view name;
};

constexpr std::array<DeliveryEntry, 3> kDeliveryTable = {{
    {CaptureDelivery::File, PRISM_CAPTURE_DELIVERY_FILE},
    {CaptureDelivery::Inline, PRISM_CAPTURE_DELIVERY_INLINE},
    {CaptureDelivery::Both, PRISM_CAPTURE_DELIVERY_BOTH},
}};

struct FormatEntry {
    CaptureFormat format;
    std::string_view name;
    std::string_view mime;
    std::string_view extension;
};

constexpr std::array<FormatEntry, 4> kFormatTable = {{
    {CaptureFormat::Auto, PRISM_CAPTURE_FORMAT_AUTO, PRISM_CAPTURE_MIME_PNG, PRISM_CAPTURE_EXT_PNG},
    {CaptureFormat::PngFast, PRISM_CAPTURE_FORMAT_PNG_FAST, PRISM_CAPTURE_MIME_PNG,
     PRISM_CAPTURE_EXT_PNG},
    {CaptureFormat::Png, PRISM_CAPTURE_FORMAT_PNG, PRISM_CAPTURE_MIME_PNG, PRISM_CAPTURE_EXT_PNG},
    {CaptureFormat::Jpeg, PRISM_CAPTURE_FORMAT_JPEG, PRISM_CAPTURE_MIME_JPEG,
     PRISM_CAPTURE_EXT_JPEG},
}};

} // namespace

std::optional<CaptureOp> ParseCaptureOp(std::string_view value) noexcept
{
    for (const auto &entry : kOpTable) {
        if (entry.name == value) {
            return entry.op;
        }
    }

    return std::nullopt;
}

std::string_view CaptureOpName(CaptureOp op) noexcept
{
    for (const auto &entry : kOpTable) {
        if (entry.op == op) {
            return entry.name;
        }
    }

    return PRISM_CAPTURE_OP_CAPTURE;
}

std::optional<CaptureDelivery> ParseCaptureDelivery(std::string_view value) noexcept
{
    for (const auto &entry : kDeliveryTable) {
        if (entry.name == value) {
            return entry.delivery;
        }
    }

    return std::nullopt;
}

std::string_view CaptureDeliveryName(CaptureDelivery delivery) noexcept
{
    for (const auto &entry : kDeliveryTable) {
        if (entry.delivery == delivery) {
            return entry.name;
        }
    }

    return PRISM_CAPTURE_DELIVERY_FILE;
}

std::optional<CaptureFormat> ParseCaptureFormat(std::string_view value) noexcept
{
    for (const auto &entry : kFormatTable) {
        if (entry.name == value) {
            return entry.format;
        }
    }

    return std::nullopt;
}

std::string_view CaptureFormatName(CaptureFormat format) noexcept
{
    for (const auto &entry : kFormatTable) {
        if (entry.format == format) {
            return entry.name;
        }
    }

    return PRISM_CAPTURE_FORMAT_PNG_FAST;
}

std::string_view CaptureMimeType(CaptureFormat format) noexcept
{
    for (const auto &entry : kFormatTable) {
        if (entry.format == format) {
            return entry.mime;
        }
    }

    return PRISM_CAPTURE_MIME_PNG;
}

std::string_view CaptureFileExtension(CaptureFormat format) noexcept
{
    for (const auto &entry : kFormatTable) {
        if (entry.format == format) {
            return entry.extension;
        }
    }

    return PRISM_CAPTURE_EXT_PNG;
}

std::filesystem::path ResolveCaptureSocketPath(const std::filesystem::path &override_path)
{
    if (!override_path.empty()) {
        return override_path;
    }

    if (const char *env_sock = std::getenv(PRISM_CAPTURE_ENV_SOCKET);
        env_sock && env_sock[0] != '\0') {
        return std::filesystem::path(env_sock);
    }

    if (const char *runtime_dir = std::getenv(PRISM_CAPTURE_ENV_XDG_RUNTIME_DIR);
        runtime_dir && runtime_dir[0] != '\0') {
        return std::filesystem::path(runtime_dir) / PRISM_CAPTURE_SOCK_SUBDIR /
               PRISM_CAPTURE_SOCK_NAME;
    }

    return std::filesystem::path("/tmp") /
           ("prism-capture-" + std::to_string(::getuid()) + ".sock");
}

std::filesystem::path ResolveCaptureOutputDir(const std::filesystem::path &override_dir)
{
    if (!override_dir.empty()) {
        return override_dir;
    }

    if (const char *runtime_dir = std::getenv(PRISM_CAPTURE_ENV_XDG_RUNTIME_DIR);
        runtime_dir && runtime_dir[0] != '\0') {
        return std::filesystem::path(runtime_dir) / PRISM_CAPTURE_OUTPUT_SUBDIR;
    }

    return std::filesystem::path("/tmp") / ("prism-screenshots-" + std::to_string(::getuid()));
}

} // namespace prism::capture
