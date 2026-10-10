#include "resource_pack_p.hpp"
#include "retained_bytes_p.hpp"
#include <algorithm>

namespace prism::runtime {
ResourcePackProvider::Data::Data(std::shared_ptr<const pack_detail::Storage> input,
                                 std::stop_token stop, ResourcePackLimits limits)
    : storage(std::move(input))
{
    using namespace pack_detail;
    const auto header = DecodeHeader(storage->Read(0, header_bytes, stop));
    if (!header.index_bytes || header.index_bytes > limits.index_bytes ||
        header.pack_bytes != storage->Size() || header.pack_bytes < header_bytes ||
        header.index_bytes > header.pack_bytes - header_bytes) {
        Invalid("Resource pack header sizes are inconsistent or exceed limits");
    }
    const auto bytes = storage->Read(header_bytes, header.index_bytes, stop);
    digest = DigestContent(bytes);
    if (digest != header.index_digest) {
        Invalid("Resource pack index digest mismatch");
    }
    index = DecodeIndex(bytes);
    payload = header_bytes + header.index_bytes;
    ValidateIndex(index, storage->Size() - payload, limits);
    for (std::size_t i = 0; i < index.entries.size(); ++i) {
        entries.emplace(index.entries[i].path, i);
    }
    for (const auto &directory : index.directories) {
        directories.emplace(directory.path, directory.entry);
    }
    CheckSourceCancellation(stop);
}

const ResourcePackEntry &ResourcePackProvider::Data::Entry(const std::string &path) const
{
    const auto found = entries.find(path);
    if (found == entries.end()) {
        throw SourceError(SourceErrorCode::Missing, "Missing resource pack entry: " + path);
    }
    return index.entries[found->second];
}

ResourcePackProvider::ResourcePackProvider(SourceProviderId id, std::shared_ptr<const Data> data,
                                           std::string uri_prefix)
    : SourceProvider(std::move(id), std::move(uri_prefix)), data_(std::move(data))
{
}

ResourcePackProvider::~ResourcePackProvider() = default;

std::shared_ptr<const ResourcePackProvider>
ResourcePackProvider::OpenFile(SourceProviderId id, const std::string &path, std::stop_token stop,
                               ResourcePackLimits limits, std::string uri_prefix)
{
    auto data =
        std::make_shared<const Data>(pack_detail::OpenStorage(path, stop, limits), stop, limits);
    return std::shared_ptr<const ResourcePackProvider>(
        new ResourcePackProvider(std::move(id), std::move(data), std::move(uri_prefix)));
}

std::shared_ptr<const ResourcePackProvider>
ResourcePackProvider::Embed(SourceProviderId id, std::string_view bytes, std::stop_token stop,
                            ResourcePackLimits limits, std::string uri_prefix)
{
    auto data =
        std::make_shared<const Data>(pack_detail::EmbedStorage(bytes, stop, limits), stop, limits);
    return std::shared_ptr<const ResourcePackProvider>(
        new ResourcePackProvider(std::move(id), std::move(data), std::move(uri_prefix)));
}

std::string ResourcePackProvider::ReadBytes(const std::string &path, std::size_t limit,
                                            std::stop_token stop) const
{
    const auto &entry = data_->Entry(path);
    if (entry.size > limit) {
        throw SourceError(SourceErrorCode::Budget, "Resource pack entry exceeds requested limit");
    }
    auto bytes = data_->storage->Read(data_->payload + entry.offset, entry.size, stop);
    if (DigestContent(bytes) != entry.content) {
        pack_detail::Invalid("Resource pack entry digest mismatch: " + path);
    }
    CheckSourceCancellation(stop);
    return bytes;
}

SourceMetadata ResourcePackProvider::Metadata(const std::string &path) const
{
    const auto &entry = data_->Entry(path);
    return {data_->digest, entry.kind, entry.media_type};
}

std::optional<std::string> ResourcePackProvider::DirectoryEntry(std::string_view path) const
{
    const auto canonical = NormalizeSourcePath(path, true);
    const auto found = data_->directories.find(canonical);
    return found == data_->directories.end() ? std::optional<std::string>{} : found->second;
}

const ResourcePackIndex &ResourcePackProvider::Index() const noexcept
{
    return data_->index;
}

ContentDigest ResourcePackProvider::ContainerDigest() const noexcept
{
    return data_->digest;
}

std::size_t ResourcePackProvider::Size() const noexcept
{
    return data_->storage->Size();
}

std::uint64_t ResourcePackProvider::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    auto bytes = sizeof(ResourcePackProvider) + sizeof(Data) + 2 * shared_bytes + IdentityBytes() +
                 data_->storage->RetainedBytes() + Storage(data_->index.entries) +
                 Storage(data_->index.directories);
    for (const auto &entry : data_->index.entries) {
        bytes += Text(entry.path) + Text(entry.media_type);
    }
    for (const auto &directory : data_->index.directories) {
        bytes += Text(directory.path) + Text(directory.entry);
    }
    for (const auto &[path, index] : data_->entries) {
        bytes += sizeof(decltype(data_->entries)::value_type) + map_node_bytes + Text(path);
    }
    for (const auto &[path, entry] : data_->directories) {
        bytes += sizeof(decltype(data_->directories)::value_type) + map_node_bytes + Text(path) +
                 Text(entry);
    }
    return bytes;
}

void ResourcePackProvider::VerifyAll(std::stop_token stop) const
{
    for (const auto &entry : data_->index.entries) {
        CheckSourceCancellation(stop);
        if (entry.kind == SourceEntryKind::Text) {
            Read(entry.path, stop);
        } else {
            ReadBinary(entry.path, std::max<std::size_t>(1, entry.size), stop);
        }
    }
}
} // namespace prism::runtime
