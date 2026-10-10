#include "prism/runtime/dsl_source.hpp"
#include "retained_bytes_p.hpp"
#include <algorithm>
#include <atomic>
#include <limits>
#include <openssl/evp.h>
#include <utility>

namespace prism::runtime {
namespace {
std::uint64_t NextProviderInstance()
{
    static std::atomic<std::uint64_t> next{1};
    auto value = next.load(std::memory_order_relaxed);
    for (;;) {
        if (value == std::numeric_limits<std::uint64_t>::max()) {
            throw SourceError(SourceErrorCode::Budget, "Provider instance identities exhausted");
        }
        if (next.compare_exchange_weak(value, value + 1, std::memory_order_relaxed)) {
            return value;
        }
    }
}
} // namespace

SourceError::SourceError(SourceErrorCode code, std::string message)
    : std::runtime_error(std::move(message)), code_(code)
{
}

SourceErrorCode SourceError::Code() const noexcept
{
    return code_;
}

ContentDigest DigestContent(std::string_view bytes)
{
    ContentDigest digest;
    unsigned length{};
    if (EVP_Digest(bytes.data(), bytes.size(), digest.bytes.data(), &length, EVP_sha256(),
                   nullptr) != 1 ||
        length != digest.bytes.size()) {
        throw SourceError(SourceErrorCode::Io, "SHA256 failed");
    }
    return digest;
}

std::string DigestHex(ContentDigest digest)
{
    constexpr char hex[] = "0123456789abcdef";
    std::string text;
    text.reserve(64);
    for (const auto byte : digest.bytes) {
        text.push_back(hex[byte >> 4]);
        text.push_back(hex[byte & 15]);
    }
    return text;
}

ContentDigest ParseDigestHex(std::string_view text)
{
    if (text.size() != 64 || text.find_first_not_of("0123456789abcdef") != text.npos) {
        throw SourceError(SourceErrorCode::InvalidEncoding, "Expected lowercase SHA256");
    }
    ContentDigest digest;
    for (std::size_t i = 0; i < 32; ++i) {
        const auto nibble = [](char c) {
            return c <= '9' ? c - '0' : c - 'a' + 10;
        };
        digest.bytes[i] =
            static_cast<unsigned char>((nibble(text[i * 2]) << 4) | nibble(text[i * 2 + 1]));
    }
    return digest;
}

void CheckSourceCancellation(std::stop_token stop)
{
    if (stop.stop_requested()) {
        throw SourceError(SourceErrorCode::Cancelled, "Source transaction cancelled");
    }
}

bool ValidSourceUtf8(std::string_view text)
{
    std::size_t i{};
    while (i < text.size()) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (!first) {
            return false;
        }
        if (first < 128) {
            continue;
        }
        unsigned remaining{};
        std::uint32_t value{}, minimum{};
        if (first >= 0xc2 && first <= 0xdf) {
            remaining = 1;
            value = first & 31;
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            remaining = 2;
            value = first & 15;
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            remaining = 3;
            value = first & 7;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (text.size() - i < remaining) {
            return false;
        }
        while (remaining--) {
            const auto next = static_cast<unsigned char>(text[i++]);
            if ((next & 0xc0) != 0x80) {
                return false;
            }
            value = (value << 6) | (next & 63);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

std::string NormalizeSourcePath(std::string_view path, bool allow_root)
{
    if (!ValidSourceUtf8(path) || path.size() > 4096 || path.starts_with('/') ||
        path.find_first_of("\\:%?#") != path.npos ||
        std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 32 || c == 127; })) {
        throw SourceError(SourceErrorCode::InvalidPath, "Invalid relative source path");
    }
    std::string result;
    std::size_t start{};
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const auto part = path.substr(start, end == path.npos ? path.size() - start : end - start);
        if (part == ".." || part.empty()) {
            throw SourceError(SourceErrorCode::InvalidPath,
                              "Source path escapes or has empty component");
        }
        if (part != ".") {
            if (!result.empty()) {
                result += '/';
            }
            result += part;
        }
        if (end == path.npos) {
            break;
        }
        start = end + 1;
        if (start == path.size()) {
            throw SourceError(SourceErrorCode::InvalidPath, "Trailing source separator");
        }
    }
    if (result.empty() && !allow_root) {
        throw SourceError(SourceErrorCode::InvalidPath, "Empty source file path");
    }
    return result;
}

SourceProvider::SourceProvider(SourceProviderId id, std::string uri_prefix)
    : id_(std::move(id)), uri_prefix_(std::move(uri_prefix)), instance_(NextProviderInstance())
{
    if (id_.value.empty() || id_.value.size() > 128 || !ValidSourceUtf8(id_.value) ||
        uri_prefix_.empty() || uri_prefix_.size() > 4096 || !ValidSourceUtf8(uri_prefix_)) {
        throw SourceError(SourceErrorCode::InvalidPath, "Invalid source provider identity");
    }
}

const SourceProviderId &SourceProvider::Id() const noexcept
{
    return id_;
}

std::uint64_t SourceBlob::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    return sizeof(SourceBlob) + shared_bytes + Text(provider.value) + Text(path) + Text(uri) +
           Text(bytes) + Text(metadata.media_type);
}

std::uint64_t SourceProvider::IdentityBytes() const noexcept
{
    return retained_detail::Text(id_.value) + retained_detail::Text(uri_prefix_);
}

SourceLease SourceProvider::Read(std::string_view path, std::stop_token stop) const
{
    auto source = ReadBinary(path, max_bytes, stop);
    if (source->metadata.kind && source->metadata.kind != SourceEntryKind::Text) {
        throw SourceError(SourceErrorCode::InvalidFormat, "Pack entry is not declared as text");
    }
    if (!ValidSourceUtf8(source->bytes)) {
        throw SourceError(SourceErrorCode::InvalidEncoding, "Source must be UTF-8 without NUL");
    }
    CheckSourceCancellation(stop);
    return source;
}

std::uint64_t SourceProvider::Instance() const noexcept
{
    return instance_;
}

SourceLease SourceProvider::ReadBinary(std::string_view path, std::size_t byte_limit,
                                       std::stop_token stop) const
{
    CheckSourceCancellation(stop);
    if (!byte_limit || byte_limit > max_binary_bytes) {
        throw SourceError(SourceErrorCode::Budget, "Invalid source byte limit");
    }
    auto canonical = NormalizeSourcePath(path);
    auto metadata = Metadata(canonical);
    if (!ValidSourceMetadata(metadata)) {
        throw SourceError(SourceErrorCode::InvalidFormat, "Invalid declared source metadata");
    }
    auto bytes = ReadBytes(canonical, byte_limit, stop);
    CheckSourceCancellation(stop);
    if (bytes.size() > byte_limit) {
        throw SourceError(SourceErrorCode::Budget, "Source exceeds byte limit");
    }
    const auto digest = DigestContent(bytes);
    CheckSourceCancellation(stop);
    const auto uri = uri_prefix_ + '/' + canonical;
    return std::make_shared<const SourceBlob>(SourceBlob{
        id_, std::move(canonical), uri, digest, std::move(bytes), instance_, std::move(metadata)});
}

MemorySourceProvider::MemorySourceProvider(SourceProviderId id,
                                           std::map<std::string, std::string> files,
                                           std::string uri_prefix)
    : SourceProvider(std::move(id), std::move(uri_prefix))
{
    for (auto &[path, bytes] : files) {
        if (bytes.size() > max_binary_bytes) {
            throw SourceError(SourceErrorCode::Budget, "Memory entry exceeds binary limit");
        }
        if (!files_.emplace(NormalizeSourcePath(path), std::move(bytes)).second) {
            throw SourceError(SourceErrorCode::InvalidPath, "Duplicate canonical source path");
        }
    }
}

std::string MemorySourceProvider::ReadBytes(const std::string &path, std::size_t byte_limit,
                                            std::stop_token stop) const
{
    CheckSourceCancellation(stop);
    const auto found = files_.find(path);
    if (found == files_.end()) {
        throw SourceError(SourceErrorCode::Missing, "Missing source: " + path);
    }
    if (found->second.size() > byte_limit) {
        throw SourceError(SourceErrorCode::Budget, "Memory entry exceeds requested byte limit");
    }
    return found->second;
}

std::uint64_t MemorySourceProvider::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    auto bytes = sizeof(MemorySourceProvider) + shared_bytes + IdentityBytes();
    for (const auto &[path, content] : files_) {
        bytes += sizeof(decltype(files_)::value_type) + map_node_bytes + Text(path) + Text(content);
    }
    return bytes;
}
} // namespace prism::runtime
