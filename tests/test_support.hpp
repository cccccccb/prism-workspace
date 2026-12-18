#pragma once

#include "prism/ir/compiled_package_ir.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace prism::test {

inline void Check(bool condition, const char *expr, const char *file, int line)
{
    if (!condition) {
        std::cerr << file << ":" << line << ": check failed: " << expr << "\n";
        std::exit(1);
    }
}

inline void WritePirFile(const ir::CompiledPackageIR &ir, const std::filesystem::path &path)
{
    const auto bytes = ir::EncodePackageIR(ir);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    Check(static_cast<bool>(out), "open pir for write", __FILE__, __LINE__);
    out.write(reinterpret_cast<const char *>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    Check(static_cast<bool>(out), "write pir bytes", __FILE__, __LINE__);
}

inline ir::CompiledPackageIR ReadPirFile(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    Check(static_cast<bool>(in), "open pir for read", __FILE__, __LINE__);
    const std::streamoff size = in.tellg();
    Check(size > 0, "non-empty pir file", __FILE__, __LINE__);
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char *>(bytes.data()), size);
    Check(static_cast<bool>(in), "read pir bytes", __FILE__, __LINE__);
    return ir::DecodePackageIR(bytes);
}

} // namespace prism::test

#define PRISM_CHECK(expr) ::prism::test::Check(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
