#include "resource_pack_p.hpp"
#include "retained_bytes_p.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace prism::runtime::pack_detail {
namespace {
bool SameFile(const struct stat &a, const struct stat &b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

std::string DescriptorPath(int fd)
{
    std::array<char, 8192> bytes;
    const auto path = "/proc/self/fd/" + std::to_string(fd);
    const auto count = readlink(path.c_str(), bytes.data(), bytes.size());
    if (count <= 0 || static_cast<std::size_t>(count) == bytes.size()) {
        throw SourceError(SourceErrorCode::Io, "Cannot inspect resource pack descriptor");
    }
    return {bytes.data(), static_cast<std::size_t>(count)};
}

class Descriptor {
public:
    explicit Descriptor(int value) : value_(value)
    {
    }

    Descriptor(Descriptor &&other) noexcept : value_(std::exchange(other.value_, -1))
    {
    }

    ~Descriptor()
    {
        if (value_ >= 0) {
            close(value_);
        }
    }

    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;

    int Get() const
    {
        return value_;
    }

private:
    int value_;
};

class FileStorage final : public Storage {
public:
    explicit FileStorage(Descriptor fd, ResourcePackLimits limits) : fd_(std::move(fd))
    {
        if (fstat(fd_.Get(), &snapshot_) != 0 || !S_ISREG(snapshot_.st_mode)) {
            throw SourceError(SourceErrorCode::Io, "Resource pack must be a regular file");
        }
        if (snapshot_.st_size < static_cast<off_t>(header_bytes) ||
            static_cast<std::uint64_t>(snapshot_.st_size) > limits.pack_bytes) {
            throw SourceError(SourceErrorCode::Budget, "Resource pack file size exceeds limits");
        }
        path_ = DescriptorPath(fd_.Get());
        Check();
    }

    std::size_t Size() const noexcept override
    {
        return static_cast<std::size_t>(snapshot_.st_size);
    }

    std::uint64_t RetainedBytes() const noexcept override
    {
        return sizeof(FileStorage) + retained_detail::shared_bytes + retained_detail::Text(path_);
    }

    std::string Read(std::uint64_t offset, std::size_t size, std::stop_token stop) const override
    {
        CheckSourceCancellation(stop);
        if (offset > Size() || size > Size() - offset) {
            Invalid("Resource pack read is out of bounds");
        }
        Check();
        std::string result(size, '\0');
        std::size_t done{};
        while (done < size) {
            CheckSourceCancellation(stop);
            const auto count =
                pread(fd_.Get(), result.data() + done, std::min<std::size_t>(16384, size - done),
                      static_cast<off_t>(offset + done));
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                throw SourceError(SourceErrorCode::Changed, "Resource pack read was truncated");
            }
            done += static_cast<std::size_t>(count);
        }
        Check();
        CheckSourceCancellation(stop);
        return result;
    }

private:
    void Check() const
    {
        struct stat current{};
        if (fstat(fd_.Get(), &current) || !SameFile(snapshot_, current) ||
            DescriptorPath(fd_.Get()) != path_ || path_.ends_with(" (deleted)")) {
            throw SourceError(SourceErrorCode::Changed, "Resource pack file changed or moved");
        }
    }

    Descriptor fd_;
    struct stat snapshot_{};
    std::string path_;
};

class ByteStorage final : public Storage {
public:
    explicit ByteStorage(std::string_view bytes) : bytes_(bytes)
    {
    }

    std::size_t Size() const noexcept override
    {
        return bytes_.size();
    }

    std::uint64_t RetainedBytes() const noexcept override
    {
        return sizeof(ByteStorage) + retained_detail::shared_bytes + retained_detail::Text(bytes_);
    }

    std::string Read(std::uint64_t offset, std::size_t size, std::stop_token stop) const override
    {
        CheckSourceCancellation(stop);
        if (offset > bytes_.size() || size > bytes_.size() - offset) {
            Invalid("Embedded resource pack read is out of bounds");
        }
        auto result = bytes_.substr(offset, size);
        CheckSourceCancellation(stop);
        return result;
    }

private:
    const std::string bytes_;
};
} // namespace

std::shared_ptr<const Storage> OpenStorage(const std::string &path, std::stop_token stop,
                                           ResourcePackLimits limits)
{
    Limits(limits);
    CheckSourceCancellation(stop);
    if (path.empty() || path.front() != '/' || !ValidSourceUtf8(path)) {
        throw SourceError(SourceErrorCode::InvalidPath,
                          "Resource pack path must be absolute UTF-8");
    }
    const auto fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        throw SourceError(errno == ENOENT ? SourceErrorCode::Missing : SourceErrorCode::Io,
                          "Cannot open resource pack");
    }
    Descriptor descriptor(fd);
    return std::make_shared<const FileStorage>(std::move(descriptor), limits);
}

std::shared_ptr<const Storage> EmbedStorage(std::string_view bytes, std::stop_token stop,
                                            ResourcePackLimits limits)
{
    Limits(limits);
    CheckSourceCancellation(stop);
    if (bytes.size() < header_bytes || bytes.size() > limits.pack_bytes) {
        throw SourceError(SourceErrorCode::Budget, "Embedded resource pack size exceeds limits");
    }
    auto result = std::make_shared<const ByteStorage>(bytes);
    CheckSourceCancellation(stop);
    return result;
}
} // namespace prism::runtime::pack_detail
