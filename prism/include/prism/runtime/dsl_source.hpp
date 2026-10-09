#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>

namespace prism::runtime {

struct ContentDigest {
    std::array<unsigned char, 32> bytes{};
    auto operator<=>(const ContentDigest &) const = default;
};

ContentDigest DigestContent(std::string_view bytes);
std::string DigestHex(ContentDigest digest);
ContentDigest ParseDigestHex(std::string_view text);

struct SourceProviderId {
    std::string value;
    auto operator<=>(const SourceProviderId &) const = default;
};

enum class SourceErrorCode {
    InvalidPath,
    InvalidEncoding,
    Missing,
    Io,
    Changed,
    Budget,
    Cancelled
};

class SourceError : public std::runtime_error {
public:
    SourceError(SourceErrorCode code, std::string message);
    SourceErrorCode Code() const noexcept;

private:
    SourceErrorCode code_;
};

// Canonical relative paths only. No parent traversal, symlinks or URI decoding.
std::string NormalizeSourcePath(std::string_view path, bool allow_root = false);
bool ValidSourceUtf8(std::string_view text);
void CheckSourceCancellation(std::stop_token stop);

struct SourceBlob {
    SourceProviderId provider;
    std::string path;
    std::string uri;
    ContentDigest digest;
    std::string bytes;
    std::uint64_t provider_instance{};
};

using SourceLease = std::shared_ptr<const SourceBlob>;

class SourceProvider {
public:
    SourceProvider(const SourceProvider &) = delete;
    SourceProvider &operator=(const SourceProvider &) = delete;
    virtual ~SourceProvider() = default;
    const SourceProviderId &Id() const noexcept;
    std::uint64_t Instance() const noexcept;
    SourceLease Read(std::string_view path, std::stop_token stop = {}) const;
    // Opaque bytes: no UTF-8 requirement or implicit DSL execution.
    SourceLease ReadBinary(std::string_view path, std::size_t byte_limit,
                           std::stop_token stop = {}) const;
    static constexpr std::size_t max_bytes = 1024 * 1024;
    static constexpr std::size_t max_binary_bytes = 256 * 1024 * 1024;

protected:
    explicit SourceProvider(SourceProviderId id, std::string uri_prefix);
    virtual std::string ReadBytes(const std::string &path, std::size_t byte_limit,
                                  std::stop_token stop) const = 0;

private:
    SourceProviderId id_;
    std::string uri_prefix_;
    std::uint64_t instance_;
};

class MemorySourceProvider final : public SourceProvider {
public:
    MemorySourceProvider(SourceProviderId id, std::map<std::string, std::string> files,
                         std::string uri_prefix = "memory://source");

private:
    std::string ReadBytes(const std::string &path, std::size_t byte_limit,
                          std::stop_token stop) const override;
    std::map<std::string, std::string> files_;
};

class DirectorySourceProvider final : public SourceProvider {
public:
    DirectorySourceProvider(SourceProviderId id, const std::string &root,
                            std::string uri_prefix = "directory://source");
    ~DirectorySourceProvider() override;

private:
    struct Root;
    std::shared_ptr<const Root> root_;
    std::string ReadBytes(const std::string &path, std::size_t byte_limit,
                          std::stop_token stop) const override;
};
} // namespace prism::runtime
