#pragma once

#include "prism/ir/compiled_package_ir.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace prism::lumen {

class Sha256Hasher {
public:
    Sha256Hasher() noexcept;

    void Update(std::span<const std::uint8_t> data) noexcept;
    void Update(std::string_view text) noexcept;
    ir::Sha256Digest Finalize() noexcept;

    static ir::Sha256Digest Hash(std::span<const std::uint8_t> data) noexcept;
    static ir::Sha256Digest Hash(std::string_view text) noexcept;

private:
    void Transform(const std::uint8_t block[64]) noexcept;

    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffer_len_{0};
    std::uint64_t total_bits_{0};
};

} // namespace prism::lumen
