#include "resource_pack_p.hpp"
#include <algorithm>

namespace prism::runtime {
namespace pack_detail {
void ValidateSpec(const ResourcePackSpec &spec, ResourcePackLimits limits)
{
    Limits(limits);
    if (spec.files.empty() || spec.files.size() > limits.entries ||
        spec.directories.size() > limits.directories) {
        throw SourceError(SourceErrorCode::Budget, "Resource pack spec collection budget exceeded");
    }
    ResourcePackIndex index;
    for (const auto &file : spec.files) {
        if (NormalizeSourcePath(file.source) != file.source) {
            Invalid("Resource pack spec source must be canonical");
        }
        index.entries.push_back({file.path, file.kind, file.media_type, 0, 0, DigestContent("")});
    }
    index.directories = spec.directories;
    std::sort(index.entries.begin(), index.entries.end(),
              [](const auto &a, const auto &b) { return a.path < b.path; });
    std::sort(index.directories.begin(), index.directories.end(),
              [](const auto &a, const auto &b) { return a.path < b.path; });
    ValidateIndex(index, 0, limits);
}
} // namespace pack_detail

std::string BuildResourcePack(std::vector<ResourcePackInput> inputs,
                              std::vector<ResourcePackDirectory> directories, std::stop_token stop,
                              ResourcePackLimits limits)
{
    using namespace pack_detail;
    Limits(limits);
    CheckSourceCancellation(stop);
    if (inputs.empty() || inputs.size() > limits.entries ||
        directories.size() > limits.directories) {
        throw SourceError(SourceErrorCode::Budget,
                          "Resource pack input collection budget exceeded");
    }
    std::sort(inputs.begin(), inputs.end(),
              [](const auto &a, const auto &b) { return a.path < b.path; });
    std::sort(directories.begin(), directories.end(),
              [](const auto &a, const auto &b) { return a.path < b.path; });
    ResourcePackIndex index;
    index.directories = std::move(directories);
    std::size_t payload{};
    for (const auto &input : inputs) {
        CheckSourceCancellation(stop);
        if (input.bytes.size() > limits.pack_bytes - header_bytes - payload) {
            throw SourceError(SourceErrorCode::Budget, "Resource pack payload exceeds limits");
        }
        if (input.kind == SourceEntryKind::Text && !ValidSourceUtf8(input.bytes)) {
            throw SourceError(SourceErrorCode::InvalidEncoding,
                              "Pack text must be UTF-8 without NUL");
        }
        index.entries.push_back({input.path, input.kind, input.media_type, payload,
                                 input.bytes.size(), DigestContent(input.bytes)});
        payload += input.bytes.size();
    }
    ValidateIndex(index, payload, limits);
    const auto encoded = EncodeIndex(index);
    if (encoded.size() > limits.index_bytes ||
        encoded.size() > limits.pack_bytes - header_bytes - payload) {
        throw SourceError(SourceErrorCode::Budget, "Resource pack index/total exceeds limits");
    }
    const Header header{encoded.size(), header_bytes + encoded.size() + payload,
                        DigestContent(encoded)};
    auto output = EncodeHeader(header);
    output.reserve(header.pack_bytes);
    output.append(encoded);
    for (const auto &input : inputs) {
        CheckSourceCancellation(stop);
        output.append(input.bytes);
    }
    CheckSourceCancellation(stop);
    return output;
}

std::string BuildResourcePackFromDirectory(const std::string &root, const ResourcePackSpec &spec,
                                           std::stop_token stop, ResourcePackLimits limits)
{
    pack_detail::ValidateSpec(spec, limits);
    CheckSourceCancellation(stop);
    DirectorySourceProvider source({"pack-build-input"}, root);
    std::vector<ResourcePackInput> inputs;
    std::size_t bytes{};
    for (const auto &file : spec.files) {
        CheckSourceCancellation(stop);
        const auto remaining = limits.pack_bytes - pack_detail::header_bytes - bytes;
        auto entry_limit = remaining;
        if (file.kind == SourceEntryKind::Text) {
            entry_limit = std::min(entry_limit, SourceProvider::max_bytes);
        } else if (file.kind == SourceEntryKind::Image) {
            entry_limit = std::min<std::size_t>(entry_limit, 16 * 1024 * 1024);
        }
        const auto input =
            source.ReadBinary(file.source, std::max<std::size_t>(1, entry_limit), stop);
        if (input->bytes.size() > remaining) {
            throw SourceError(SourceErrorCode::Budget, "Resource pack sources exceed budget");
        }
        bytes += input->bytes.size();
        inputs.push_back({file.path, file.kind, file.media_type, input->bytes});
    }
    return BuildResourcePack(std::move(inputs), spec.directories, stop, limits);
}
} // namespace prism::runtime
