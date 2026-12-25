#include "prism/lumen/compiler.hpp"

#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

enum class CliCommand : std::uint8_t {
    Check = 0,
    Compile,
    EmitCpp,
    Inspect,
};

enum class CliFlag : std::uint8_t {
    Output = 0,
    Namespace,
    Json,
    VerifyAssets,
    StdRoot,
};

constexpr std::array<std::pair<std::string_view, CliCommand>, 4> kCommands = {{
    {"check", CliCommand::Check},
    {"compile", CliCommand::Compile},
    {"emit-cpp", CliCommand::EmitCpp},
    {"inspect", CliCommand::Inspect},
}};

constexpr std::array<std::pair<std::string_view, CliFlag>, 5> kFlags = {{
    {"-o", CliFlag::Output},
    {"--namespace", CliFlag::Namespace},
    {"--json", CliFlag::Json},
    {"--verify-assets", CliFlag::VerifyAssets},
    {"--std-root", CliFlag::StdRoot},
}};

static std::optional<CliCommand> ParseCommand(std::string_view name) noexcept
{
    for (const auto &[label, cmd] : kCommands) {
        if (label == name) {
            return cmd;
        }
    }
    return std::nullopt;
}

static std::optional<CliFlag> ParseFlag(std::string_view name) noexcept
{
    for (const auto &[label, flag] : kFlags) {
        if (label == name) {
            return flag;
        }
    }
    return std::nullopt;
}

static void PrintUsage()
{
    std::cerr
        << "Usage:\n"
        << "  prismc check <entry.prism> [--json] [--verify-assets] [--std-root <dir>]\n"
        << "  prismc compile <entry.prism> -o <out.pir> [--json] [--verify-assets] [--std-root "
           "<dir>]\n"
        << "  prismc emit-cpp <entry.prism> --namespace <ns> -o <out.hpp> [--std-root <dir>]\n"
        << "  prismc inspect <file.pir>\n";
}

static bool WriteBinaryFile(const std::filesystem::path &path, std::span<const std::uint8_t> bytes)
{
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out.write(reinterpret_cast<const char *>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

static bool WriteTextFile(const std::filesystem::path &path, std::string_view text)
{
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

static std::vector<std::uint8_t> ReadBinaryFile(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open file: " + path.string());
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static void PrintSummaryLine(const prism::ir::CompiledPackageIR &ir,
                             const prism::ir::IRSummary &summary, double elapsed_ms)
{
    std::cout << "prismc: ok '" << ir.String(ir.app_name) << "' (" << elapsed_ms << " ms)\n"
              << "  nodes=" << summary.node_count << " presets=" << summary.preset_count
              << " slots=" << summary.slot_count << " actions=" << summary.action_count
              << " regions=" << summary.region_count << " keyed_lists=" << summary.keyed_list_count
              << "\n"
              << "  exprs=" << summary.expr_count << " slot_deps=" << summary.slot_dep_count
              << " chunks=" << summary.chunk_count << " (static=" << summary.static_chunk_count
              << ", cache_boundaries=" << summary.cache_boundary_count << ")\n"
              << "  semantics=" << summary.semantic_node_count << " assets=" << summary.asset_count
              << " behaviors=" << summary.reactive_behavior_count
              << " flips=" << summary.layout_flip_count
              << " shared_keys=" << summary.shared_key_count
              << " pir_bytes=" << summary.encoded_bytes
              << " string_pool=" << summary.string_pool_bytes << "\n";
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 3) {
        PrintUsage();
        return 2;
    }

    const auto command = ParseCommand(argv[1]);
    if (!command) {
        std::cerr << "prismc: unknown command '" << argv[1] << "'\n";
        PrintUsage();
        return 2;
    }

    const std::filesystem::path input_path = argv[2];
    std::filesystem::path output_path;
    std::string cpp_namespace = "prism::app::ui";
    bool json_output = false;
    prism::lumen::CompileOptions options;

    for (int i = 3; i < argc; ++i) {
        const auto flag = ParseFlag(argv[i]);
        if (!flag) {
            std::cerr << "prismc: unknown argument '" << argv[i] << "'\n";
            PrintUsage();
            return 2;
        }
        if (*flag == CliFlag::Output && i + 1 < argc) {
            output_path = argv[++i];
        } else if (*flag == CliFlag::Namespace && i + 1 < argc) {
            cpp_namespace = argv[++i];
        } else if (*flag == CliFlag::Json) {
            json_output = true;
        } else if (*flag == CliFlag::VerifyAssets) {
            options.verify_assets = true;
        } else if (*flag == CliFlag::StdRoot && i + 1 < argc) {
            options.std_root = argv[++i];
        } else {
            std::cerr << "prismc: missing value for argument '" << argv[i] << "'\n";
            PrintUsage();
            return 2;
        }
    }

    try {
        if (*command == CliCommand::Inspect) {
            const auto raw = ReadBinaryFile(input_path);
            const auto ir = prism::ir::DecodePackageIR(raw);
            const auto summary = prism::ir::SummarizePackageIR(ir);
            std::cout << prism::lumen::FormatIRReportJson(ir, summary) << '\n';
            return 0;
        }

        const auto t0 = std::chrono::steady_clock::now();
        const auto compiled = prism::lumen::CompileFile(input_path, options);
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        if (*command == CliCommand::Check) {
            if (json_output) {
                std::cout << prism::lumen::FormatIRReportJson(compiled.ir, compiled.summary)
                          << '\n';
            } else {
                PrintSummaryLine(compiled.ir, compiled.summary, elapsed_ms);
            }
            return 0;
        }

        if (*command == CliCommand::Compile) {
            if (output_path.empty()) {
                std::cerr << "prismc compile requires -o <out.pir>\n";
                return 2;
            }
            const auto bytes = prism::ir::EncodePackageIR(compiled.ir);
            if (!WriteBinaryFile(output_path, bytes)) {
                std::cerr << "prismc: failed writing " << output_path << '\n';
                return 1;
            }
            if (json_output) {
                std::cout << prism::lumen::FormatIRReportJson(compiled.ir, compiled.summary)
                          << '\n';
            } else {
                PrintSummaryLine(compiled.ir, compiled.summary, elapsed_ms);
            }
            return 0;
        }

        if (output_path.empty()) {
            std::cerr << "prismc emit-cpp requires -o <out.hpp>\n";
            return 2;
        }
        const std::string header = prism::lumen::EmitCppContractHeader(compiled.ir, cpp_namespace);
        if (!WriteTextFile(output_path, header)) {
            std::cerr << "prismc: failed writing " << output_path << '\n';
            return 1;
        }
        std::cout << "prismc: emitted C++ contract header -> " << output_path << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "prismc error: " << error.what() << '\n';
        return 1;
    }
}
