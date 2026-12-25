#pragma once

#include "prism/ir/compiled_package_ir.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <vector>

namespace prism::ir::detail {

inline constexpr std::size_t kPirVectorLimit = 131072U;

class BinaryWriter {
public:
    void WriteU8(std::uint8_t value)
    {
        bytes_.push_back(value);
    }

    void WriteU16(std::uint16_t value)
    {
        bytes_.push_back(static_cast<std::uint8_t>(value & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    }

    void WriteU32(std::uint32_t value)
    {
        bytes_.push_back(static_cast<std::uint8_t>(value & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
        bytes_.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
    }

    void WriteU64(std::uint64_t value)
    {
        WriteU32(static_cast<std::uint32_t>(value & 0xFFFFFFFFULL));
        WriteU32(static_cast<std::uint32_t>((value >> 32U) & 0xFFFFFFFFULL));
    }

    void WriteF64(double value)
    {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        WriteU64(bits);
    }

    void WriteBytes(const void *data, std::size_t size)
    {
        const auto *ptr = static_cast<const std::uint8_t *>(data);
        bytes_.insert(bytes_.end(), ptr, ptr + size);
    }

    void WriteSlice(StringSlice slice)
    {
        WriteU32(slice.offset);
        WriteU32(slice.length);
    }

    void WriteRange(IndexRange range)
    {
        WriteU32(range.offset);
        WriteU32(range.count);
    }

    void WriteScalar(const ScalarValue &val)
    {
        WriteU8(static_cast<std::uint8_t>(val.kind));
        WriteF64(val.number_value);
        WriteU32(val.u32_a);
        WriteU32(val.u32_b);
    }

    std::vector<std::uint8_t> Take()
    {
        return std::move(bytes_);
    }

    std::span<const std::uint8_t> View() const noexcept
    {
        return bytes_;
    }

private:
    std::vector<std::uint8_t> bytes_;
};

class BinaryReader {
public:
    explicit BinaryReader(std::span<const std::uint8_t> bytes) : bytes_(bytes)
    {
    }

    std::uint8_t ReadU8()
    {
        Require(1);
        return bytes_[offset_++];
    }

    std::uint16_t ReadU16()
    {
        Require(2);
        const std::uint16_t v = static_cast<std::uint16_t>(bytes_[offset_]) |
                                (static_cast<std::uint16_t>(bytes_[offset_ + 1]) << 8U);
        offset_ += 2;
        return v;
    }

    std::uint32_t ReadU32()
    {
        Require(4);
        const std::uint32_t v = static_cast<std::uint32_t>(bytes_[offset_]) |
                                (static_cast<std::uint32_t>(bytes_[offset_ + 1]) << 8U) |
                                (static_cast<std::uint32_t>(bytes_[offset_ + 2]) << 16U) |
                                (static_cast<std::uint32_t>(bytes_[offset_ + 3]) << 24U);
        offset_ += 4;
        return v;
    }

    std::uint64_t ReadU64()
    {
        const std::uint64_t lo = ReadU32();
        const std::uint64_t hi = ReadU32();
        return lo | (hi << 32U);
    }

    double ReadF64()
    {
        const std::uint64_t bits = ReadU64();
        double out = 0.0;
        std::memcpy(&out, &bits, sizeof(out));
        return out;
    }

    void ReadBytes(void *dst, std::size_t size)
    {
        Require(size);
        std::memcpy(dst, bytes_.data() + offset_, size);
        offset_ += size;
    }

    StringSlice ReadSlice()
    {
        const std::uint32_t off = ReadU32();
        const std::uint32_t len = ReadU32();
        return {off, len};
    }

    IndexRange ReadRange()
    {
        const std::uint32_t off = ReadU32();
        const std::uint32_t cnt = ReadU32();
        return {off, cnt};
    }

    ScalarValue ReadScalar()
    {
        ScalarValue val;
        val.kind = static_cast<ValueKind>(ReadU8());
        val.number_value = ReadF64();
        val.u32_a = ReadU32();
        val.u32_b = ReadU32();
        return val;
    }

    std::size_t Remaining() const noexcept
    {
        return bytes_.size() - offset_;
    }

private:
    void Require(std::size_t count) const
    {
        if (count > bytes_.size() - offset_) {
            throw std::runtime_error("Truncated .pir binary payload");
        }
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t offset_{0};
};

template <typename T, typename WriteFn>
inline void WriteVector(BinaryWriter &w, const std::vector<T> &vec, WriteFn &&fn)
{
    w.WriteU32(static_cast<std::uint32_t>(vec.size()));
    for (const auto &item : vec) {
        fn(w, item);
    }
}

template <typename T, typename ReadFn>
inline std::vector<T> ReadVector(BinaryReader &r, std::size_t max_count, ReadFn &&fn)
{
    const std::uint32_t count = r.ReadU32();
    if (count > max_count) {
        throw std::runtime_error(".pir vector count exceeds safety limit");
    }
    std::vector<T> vec;
    vec.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        vec.push_back(fn(r));
    }
    return vec;
}

void WriteReactiveSections(BinaryWriter &w, const CompiledPackageIR &ir);
void ReadAndValidateReactiveSections(BinaryReader &r, CompiledPackageIR &ir);
void WriteModelSections(BinaryWriter &w, const CompiledPackageIR &ir);
void ReadAndValidateModelSections(BinaryReader &r, CompiledPackageIR &ir);

} // namespace prism::ir::detail
