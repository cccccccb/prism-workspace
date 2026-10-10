#pragma once
#include "prism/runtime/resource_pack.hpp"
#include <map>

namespace prism::runtime::pack_detail {
constexpr std::size_t header_bytes = 56;

struct Header {
    std::uint64_t index_bytes{}, pack_bytes{};
    ContentDigest index_digest;
};

class Storage {
public:
    virtual ~Storage() = default;
    virtual std::string Read(std::uint64_t offset, std::size_t size,
                             std::stop_token stop) const = 0;
    virtual std::size_t Size() const noexcept = 0;
    virtual std::uint64_t RetainedBytes() const noexcept = 0;
};

std::shared_ptr<const Storage> OpenStorage(const std::string &, std::stop_token,
                                           ResourcePackLimits);
std::shared_ptr<const Storage> EmbedStorage(std::string_view, std::stop_token, ResourcePackLimits);
void Limits(ResourcePackLimits);
[[noreturn]] void Invalid(std::string message);
Header DecodeHeader(std::string_view bytes);
std::string EncodeHeader(const Header &header);
ResourcePackIndex DecodeIndex(std::string_view bytes);
std::string EncodeIndex(const ResourcePackIndex &index);
void ValidateIndex(const ResourcePackIndex &, std::size_t payload, ResourcePackLimits);
void ValidateEntry(const ResourcePackEntry &);
void ValidateSpec(const ResourcePackSpec &, ResourcePackLimits);
} // namespace prism::runtime::pack_detail

namespace prism::runtime {
struct ResourcePackProvider::Data {
    std::shared_ptr<const pack_detail::Storage> storage;
    ResourcePackIndex index;
    ContentDigest digest;
    std::uint64_t payload{};
    std::map<std::string, std::size_t, std::less<>> entries;
    std::map<std::string, std::string, std::less<>> directories;

    Data(std::shared_ptr<const pack_detail::Storage>, std::stop_token, ResourcePackLimits);
    const ResourcePackEntry &Entry(const std::string &) const;
};
} // namespace prism::runtime
