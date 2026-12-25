#pragma once

#include "prism/compiler/error.hpp"
#include "prism/ir/compiled_package_ir.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace prism::lumen {

struct CompileOptions {
    std::filesystem::path package_root{};
    std::filesystem::path std_root{};
    std::filesystem::path assets_dir{"assets"};
    bool verify_assets{false};
    std::size_t max_modules{128};
    std::size_t max_nodes{32768};
    std::size_t max_expr_steps{ir::kMaxExprSteps};
    std::size_t max_expr_depth{ir::kMaxExprDepth};
};

struct CompileResult {
    ir::CompiledPackageIR ir;
    ir::IRSummary summary;
};

CompileResult CompileFile(const std::filesystem::path &entry_path,
                          const CompileOptions &options = {});

CompileResult CompileMemory(std::string_view source, std::string_view uri = "<memory>",
                            const CompileOptions &options = {});

std::string EmitCppContractHeader(const ir::CompiledPackageIR &ir, std::string_view cpp_namespace);

std::string FormatIRReportJson(const ir::CompiledPackageIR &ir, const ir::IRSummary &summary);

} // namespace prism::lumen
