#pragma once
#include "prism/runtime/dsl_source.hpp"
#include <span>
#include <vector>

namespace prism::runtime {
struct ResourcePackLimits {
    std::size_t index_bytes{1024 * 1024};
    std::size_t entries{8192};
    std::size_t directories{1024};
    std::size_t pack_bytes{256 * 1024 * 1024};
};

struct ResourcePackEntry {
    std::string path;
    SourceEntryKind kind{SourceEntryKind::Binary};
    std::string media_type;
    // Offset relative to the payload, not a process address or file pointer.
    std::uint64_t offset{}, size{};
    ContentDigest content;
};

struct ResourcePackDirectory {
    std::string path;
    // Canonical provider-relative path within this directory.
    std::string entry;
};

struct ResourcePackIndex {
    std::vector<ResourcePackEntry> entries;
    std::vector<ResourcePackDirectory> directories;
};

struct ResourcePackInput {
    std::string path;
    SourceEntryKind kind{SourceEntryKind::Binary};
    std::string media_type{"application/octet-stream"};
    std::string bytes;
};

struct ResourcePackFile {
    std::string path;
    std::string source;
    SourceEntryKind kind{SourceEntryKind::Binary};
    std::string media_type{"application/octet-stream"};
};

struct ResourcePackSpec {
    std::vector<ResourcePackFile> files;
    std::vector<ResourcePackDirectory> directories;
};

ResourcePackSpec DecodeResourcePackSpec(std::string_view text);
std::string EncodeResourcePackSpec(const ResourcePackSpec &spec);
std::string BuildResourcePack(std::vector<ResourcePackInput> inputs,
                              std::vector<ResourcePackDirectory> directories = {},
                              std::stop_token stop = {}, ResourcePackLimits limits = {});
std::string BuildResourcePackFromDirectory(const std::string &root, const ResourcePackSpec &spec,
                                           std::stop_token stop = {},
                                           ResourcePackLimits limits = {});

class ResourcePackProvider final : public SourceProvider {
public:
    static std::shared_ptr<const ResourcePackProvider>
    OpenFile(SourceProviderId id, const std::string &path, std::stop_token stop = {},
             ResourcePackLimits limits = {}, std::string uri_prefix = "pack://source");
    // Copies bounded bytes into immutable owned storage. Caller memory can then be released.
    static std::shared_ptr<const ResourcePackProvider>
    Embed(SourceProviderId id, std::string_view bytes, std::stop_token stop = {},
          ResourcePackLimits limits = {}, std::string uri_prefix = "pack://source");
    ~ResourcePackProvider() override;
    std::optional<std::string> DirectoryEntry(std::string_view path) const override;
    const ResourcePackIndex &Index() const noexcept;
    ContentDigest ContainerDigest() const noexcept;
    std::size_t Size() const noexcept;
    std::uint64_t RetainedBytes() const noexcept override;
    // Runtime validates index eagerly and content on each read; tools may verify all content.
    void VerifyAll(std::stop_token stop = {}) const;

private:
    struct Data;
    ResourcePackProvider(SourceProviderId, std::shared_ptr<const Data>, std::string);
    std::string ReadBytes(const std::string &, std::size_t, std::stop_token) const override;
    SourceMetadata Metadata(const std::string &) const override;
    std::shared_ptr<const Data> data_;
};
} // namespace prism::runtime
