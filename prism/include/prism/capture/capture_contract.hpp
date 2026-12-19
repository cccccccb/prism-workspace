#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

#define PRISM_CAPTURE_ENV_XDG_RUNTIME_DIR "XDG_RUNTIME_DIR"
#define PRISM_CAPTURE_ENV_SOCKET "PRISM_CAPTURE_SOCKET"
#define PRISM_CAPTURE_SOCK_SUBDIR "prism"
#define PRISM_CAPTURE_SOCK_NAME "capture.sock"
#define PRISM_CAPTURE_OUTPUT_SUBDIR "prism/screenshots"
#define PRISM_CAPTURE_FILE_PREFIX "shot-"

#define PRISM_CAPTURE_OP_CAPTURE "capture"
#define PRISM_CAPTURE_OP_STATUS "status"
#define PRISM_CAPTURE_OP_MCP_INVOKE "mcp_invoke"
#define PRISM_CAPTURE_OP_MCP_OVERVIEW "mcp_overview"

#define PRISM_CAPTURE_DELIVERY_FILE "file"
#define PRISM_CAPTURE_DELIVERY_INLINE "inline"
#define PRISM_CAPTURE_DELIVERY_BOTH "both"

#define PRISM_CAPTURE_FORMAT_AUTO "auto"
#define PRISM_CAPTURE_FORMAT_PNG_FAST "png_fast"
#define PRISM_CAPTURE_FORMAT_PNG "png"
#define PRISM_CAPTURE_FORMAT_JPEG "jpeg"

#define PRISM_CAPTURE_MIME_PNG "image/png"
#define PRISM_CAPTURE_MIME_JPEG "image/jpeg"
#define PRISM_CAPTURE_EXT_PNG ".png"
#define PRISM_CAPTURE_EXT_JPEG ".jpg"

namespace prism::capture {

enum class CaptureOp : std::uint8_t {
    Capture,
    Status,
    McpInvoke,
    McpOverview,
};

enum class CaptureDelivery : std::uint8_t {
    File,
    Inline,
    Both,
};

enum class CaptureFormat : std::uint8_t {
    Auto,
    PngFast,
    Png,
    Jpeg,
};

struct CaptureRequestDto {
    std::string op{PRISM_CAPTURE_OP_CAPTURE};
    std::string output;
    std::string delivery{PRISM_CAPTURE_DELIVERY_FILE};
    std::string format{PRISM_CAPTURE_FORMAT_AUTO};
    std::uint32_t max_width{0};
    std::uint32_t jpeg_quality{85};
    bool overlay_cursor{true};
};

struct CaptureReplyDto {
    bool ok{false};
    std::string error;
    std::string output_name;
    std::string delivery;
    std::string format;
    std::string mime_type;
    std::string file_path;
    std::string data_base64;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t native_width{0};
    std::uint32_t native_height{0};
    std::size_t encoded_bytes{0};
    std::uint64_t capture_ms{0};
    std::uint64_t encode_ms{0};
    std::uint64_t total_ms{0};
    bool coalesced{false};
    bool jpeg_available{false};
    std::size_t retained_limit{0};
    std::size_t active_workers{0};
    std::uint64_t total_captures{0};
    std::uint64_t coalesced_hits{0};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CaptureRequestDto, op, output, delivery, format,
                                                max_width, jpeg_quality, overlay_cursor)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CaptureReplyDto, ok, error, output_name, delivery,
                                                format, mime_type, file_path, data_base64, width,
                                                height, native_width, native_height, encoded_bytes,
                                                capture_ms, encode_ms, total_ms, coalesced,
                                                jpeg_available, retained_limit, active_workers,
                                                total_captures, coalesced_hits)

std::optional<CaptureOp> ParseCaptureOp(std::string_view value) noexcept;
std::string_view CaptureOpName(CaptureOp op) noexcept;

std::optional<CaptureDelivery> ParseCaptureDelivery(std::string_view value) noexcept;
std::string_view CaptureDeliveryName(CaptureDelivery delivery) noexcept;

std::optional<CaptureFormat> ParseCaptureFormat(std::string_view value) noexcept;
std::string_view CaptureFormatName(CaptureFormat format) noexcept;
std::string_view CaptureMimeType(CaptureFormat format) noexcept;
std::string_view CaptureFileExtension(CaptureFormat format) noexcept;

std::filesystem::path ResolveCaptureSocketPath(const std::filesystem::path &override_path = {});
std::filesystem::path ResolveCaptureOutputDir(const std::filesystem::path &override_dir = {});

} // namespace prism::capture
