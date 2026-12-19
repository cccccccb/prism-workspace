#include "capture_server_p.hpp"

#include "prism/capture/capture_contract.hpp"

#include <array>
#include <atomic>
#include <charconv>
#include <csignal>
#include <iostream>
#include <string_view>

#define PRISM_CAPTURED_NAME "prism-captured"
#define PRISM_CAPTURED_CLI_HELP_SHORT "-h"
#define PRISM_CAPTURED_CLI_HELP_LONG "--help"
#define PRISM_CAPTURED_CLI_SOCKET "--socket"
#define PRISM_CAPTURED_CLI_WAYLAND "--wayland-display"
#define PRISM_CAPTURED_CLI_OUTPUT_DIR "--output-dir"
#define PRISM_CAPTURED_CLI_DEFAULT_FORMAT "--default-file-format"
#define PRISM_CAPTURED_CLI_WORKERS "--workers"
#define PRISM_CAPTURED_CLI_MAX_RETAINED "--max-retained"
#define PRISM_CAPTURED_CLI_COALESCE_MS "--coalesce-ms"

namespace {

enum class CapturedCliOption : std::uint8_t {
    Help,
    Socket,
    WaylandDisplay,
    OutputDir,
    DefaultFileFormat,
    Workers,
    MaxRetained,
    CoalesceMs,
};

struct CliOptionSpec {
    CapturedCliOption option;
    std::string_view flag;
    bool takes_value;
};

constexpr std::array<CliOptionSpec, 9> kCliOptions = {{
    {CapturedCliOption::Help, PRISM_CAPTURED_CLI_HELP_SHORT, false},
    {CapturedCliOption::Help, PRISM_CAPTURED_CLI_HELP_LONG, false},
    {CapturedCliOption::Socket, PRISM_CAPTURED_CLI_SOCKET, true},
    {CapturedCliOption::WaylandDisplay, PRISM_CAPTURED_CLI_WAYLAND, true},
    {CapturedCliOption::OutputDir, PRISM_CAPTURED_CLI_OUTPUT_DIR, true},
    {CapturedCliOption::DefaultFileFormat, PRISM_CAPTURED_CLI_DEFAULT_FORMAT, true},
    {CapturedCliOption::Workers, PRISM_CAPTURED_CLI_WORKERS, true},
    {CapturedCliOption::MaxRetained, PRISM_CAPTURED_CLI_MAX_RETAINED, true},
    {CapturedCliOption::CoalesceMs, PRISM_CAPTURED_CLI_COALESCE_MS, true},
}};

std::atomic<bool> g_stop_requested{false};

static void HandleSignal(int) noexcept
{
    g_stop_requested.store(true, std::memory_order_release);
}

static const CliOptionSpec *FindOption(std::string_view arg) noexcept
{
    for (const auto &entry : kCliOptions) {
        if (entry.flag == arg) {
            return &entry;
        }
    }

    return nullptr;
}

static bool ParseU32(std::string_view text, std::uint32_t &out) noexcept
{
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc{} && ptr == text.data() + text.size();
}

static void PrintUsage()
{
    std::cerr << "Usage: " << PRISM_CAPTURED_NAME << " [options]\n"
              << "  " << PRISM_CAPTURED_CLI_SOCKET << " <path>               Override UDS socket\n"
              << "  " << PRISM_CAPTURED_CLI_WAYLAND << " <name>      Target WAYLAND_DISPLAY\n"
              << "  " << PRISM_CAPTURED_CLI_OUTPUT_DIR << " <dir>           Screenshot output dir\n"
              << "  " << PRISM_CAPTURED_CLI_DEFAULT_FORMAT
              << " <fmt>   Default file format (png_fast|png|jpeg)\n"
              << "  " << PRISM_CAPTURED_CLI_WORKERS << " <n>                Encode worker threads\n"
              << "  " << PRISM_CAPTURED_CLI_MAX_RETAINED
              << " <n>           Rolling retained files\n"
              << "  " << PRISM_CAPTURED_CLI_COALESCE_MS
              << " <ms>         Frame coalescing window\n";
}

} // namespace

int main(int argc, char **argv)
{
    std::filesystem::path socket_path;
    prism::capture::PipelineConfig config;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto *spec = FindOption(arg);
        if (!spec) {
            std::cerr << PRISM_CAPTURED_NAME << ": unknown option '" << arg << "'\n";
            return 2;
        }

        if (spec->option == CapturedCliOption::Help) {
            PrintUsage();
            return 0;
        }

        if (i + 1 >= argc) {
            std::cerr << PRISM_CAPTURED_NAME << ": option '" << arg << "' requires a value\n";
            return 2;
        }

        const std::string_view value(argv[++i]);
        std::uint32_t parsed_u32 = 0;
        switch (spec->option) {
        case CapturedCliOption::Socket:
            socket_path = value;
            break;
        case CapturedCliOption::WaylandDisplay:
            config.wayland_display = std::string(value);
            break;
        case CapturedCliOption::OutputDir:
            config.output_dir = value;
            break;
        case CapturedCliOption::DefaultFileFormat: {
            const auto fmt = prism::capture::ParseCaptureFormat(value);
            if (!fmt) {
                std::cerr << PRISM_CAPTURED_NAME << ": invalid format '" << value << "'\n";
                return 2;
            }
            config.default_file_format = *fmt;
            break;
        }
        case CapturedCliOption::Workers:
            if (!ParseU32(value, parsed_u32) || parsed_u32 == 0) {
                std::cerr << PRISM_CAPTURED_NAME << ": invalid worker count\n";
                return 2;
            }
            config.worker_count = parsed_u32;
            break;
        case CapturedCliOption::MaxRetained:
            if (!ParseU32(value, parsed_u32)) {
                std::cerr << PRISM_CAPTURED_NAME << ": invalid max-retained count\n";
                return 2;
            }
            config.max_retained_files = parsed_u32;
            break;
        case CapturedCliOption::CoalesceMs:
            if (!ParseU32(value, parsed_u32)) {
                std::cerr << PRISM_CAPTURED_NAME << ": invalid coalesce-ms value\n";
                return 2;
            }
            config.coalesce_window_ms = parsed_u32;
            break;
        case CapturedCliOption::Help:
            break;
        }
    }

    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, HandleSignal);
    std::signal(SIGTERM, HandleSignal);

    prism::capture::CaptureServer server(std::move(socket_path), std::move(config));
    std::string diag;
    if (!server.Start(&diag)) {
        std::cerr << PRISM_CAPTURED_NAME << ": failed to start: " << diag << '\n';
        return 1;
    }

    return server.Run(g_stop_requested);
}
