#include "resource_pack_p.hpp"
#include <algorithm>
#include <limits>
#include <set>

namespace prism::runtime::pack_detail {
void Invalid(std::string message)
{
    throw SourceError(SourceErrorCode::InvalidFormat, std::move(message));
}

void Limits(ResourcePackLimits limits)
{
    if (!limits.index_bytes || limits.index_bytes > 1024 * 1024 || !limits.entries ||
        limits.entries > 8192 || !limits.directories || limits.directories > 1024 ||
        limits.pack_bytes < header_bytes || limits.pack_bytes > 256 * 1024 * 1024) {
        throw SourceError(SourceErrorCode::Budget, "Invalid resource pack limits");
    }
}

namespace {
std::uint64_t LittleEndian(std::string_view bytes)
{
    std::uint64_t value{};
    for (unsigned i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[i])) << (i * 8);
    }
    return value;
}

void Append(std::string &out, std::uint64_t value)
{
    for (unsigned i = 0; i < 8; ++i) {
        out.push_back(static_cast<char>(value >> (i * 8)));
    }
}

void Canonical(std::string_view value, bool root = false)
{
    if (NormalizeSourcePath(value, root) != value) {
        Invalid("Noncanonical resource pack path");
    }
}
} // namespace

Header DecodeHeader(std::string_view bytes)
{
    if (bytes.size() != header_bytes || bytes.substr(0, 8) != "PRISMRES") {
        Invalid("Invalid resource pack magic/header");
    }
    Header header{LittleEndian(bytes.substr(8, 8)), LittleEndian(bytes.substr(16, 8)), {}};
    std::copy_n(reinterpret_cast<const unsigned char *>(bytes.data() + 24), 32,
                header.index_digest.bytes.begin());
    return header;
}

std::string EncodeHeader(const Header &header)
{
    std::string out = "PRISMRES";
    Append(out, header.index_bytes);
    Append(out, header.pack_bytes);
    out.append(reinterpret_cast<const char *>(header.index_digest.bytes.data()), 32);
    return out;
}

void ValidateEntry(const ResourcePackEntry &entry)
{
    Canonical(entry.path);
    ContentDigest declaration;
    declaration.bytes[0] = 1;
    SourceMetadata metadata{declaration, entry.kind, entry.media_type};
    if (!ValidSourceMetadata(metadata) || entry.content == ContentDigest{}) {
        Invalid("Invalid resource pack entry kind/media/digest");
    }
    if ((entry.kind == SourceEntryKind::Text && entry.size > SourceProvider::max_bytes) ||
        (entry.kind == SourceEntryKind::Image && entry.size > 16 * 1024 * 1024)) {
        throw SourceError(SourceErrorCode::Budget, "Resource pack entry exceeds kind limit");
    }
}

void ValidateIndex(const ResourcePackIndex &index, std::size_t payload, ResourcePackLimits limits)
{
    if (index.entries.empty() || index.entries.size() > limits.entries ||
        index.directories.size() > limits.directories) {
        throw SourceError(SourceErrorCode::Budget,
                          "Resource pack index collection budget exceeded");
    }
    std::set<std::string> files;
    std::string previous;
    std::uint64_t end{};
    for (const auto &entry : index.entries) {
        ValidateEntry(entry);
        if (entry.path <= previous || entry.offset != end || end > payload ||
            entry.size > payload - end) {
            Invalid("Resource pack entries must be unique, sorted, contiguous and in bounds");
        }
        files.insert(entry.path);
        previous = entry.path;
        end += entry.size;
    }
    if (end != payload) {
        Invalid("Resource pack payload has unindexed bytes");
    }
    std::optional<std::string> previous_directory;
    for (const auto &directory : index.directories) {
        Canonical(directory.path, true);
        Canonical(directory.entry);
        if ((previous_directory && directory.path <= *previous_directory) ||
            !files.contains(directory.entry) || files.contains(directory.path) ||
            (!directory.path.empty() && !directory.entry.starts_with(directory.path + '/'))) {
            Invalid("Invalid resource pack directory entry");
        }
        previous_directory = directory.path;
    }
    // A file cannot simultaneously be an implicit directory containing another entry.
    for (const auto &entry : index.entries) {
        auto slash = entry.path.find('/');
        while (slash != entry.path.npos) {
            if (files.contains(entry.path.substr(0, slash))) {
                Invalid("Resource pack file/directory path collision");
            }
            slash = entry.path.find('/', slash + 1);
        }
    }
}
} // namespace prism::runtime::pack_detail
