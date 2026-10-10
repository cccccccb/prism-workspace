#include "prism/runtime/dsl_source.hpp"
#include "retained_bytes_p.hpp"
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace prism::runtime {
namespace {
class FileDescriptor {
public:
    explicit FileDescriptor(int fd) : fd_(fd)
    {
        if (fd_ < 0) {
            throw SourceError(errno == ENOENT ? SourceErrorCode::Missing : SourceErrorCode::Io,
                              "Cannot open rooted source");
        }
    }

    ~FileDescriptor()
    {
        close(fd_);
    }

    FileDescriptor(const FileDescriptor &) = delete;
    FileDescriptor &operator=(const FileDescriptor &) = delete;

    int Get() const
    {
        return fd_;
    }

private:
    int fd_;
};

std::string DescriptorPath(int fd)
{
    std::array<char, 8192> bytes;
    const auto path = "/proc/self/fd/" + std::to_string(fd);
    const auto size = readlink(path.c_str(), bytes.data(), bytes.size());
    if (size <= 0 || static_cast<std::size_t>(size) == bytes.size()) {
        throw SourceError(SourceErrorCode::Io, "Cannot inspect opened source");
    }
    const std::string result(bytes.data(), size);
    if (result.ends_with(" (deleted)")) {
        throw SourceError(SourceErrorCode::Changed, "Source directory or file was removed");
    }
    return result;
}

void CheckContained(int root, int file, const std::string &expected_root)
{
    const auto root_path = DescriptorPath(root);
    if (root_path != expected_root ||
        !DescriptorPath(file).starts_with(root_path == "/" ? root_path : root_path + '/')) {
        throw SourceError(SourceErrorCode::Changed, "Opened source moved outside its root");
    }
}

bool SameFile(const struct stat &a, const struct stat &b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}
} // namespace

struct DirectorySourceProvider::Root {
    FileDescriptor fd;
    std::string path;

    explicit Root(const std::string &root)
        : fd(open(root.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)),
          path(DescriptorPath(fd.Get()))
    {
    }
};

DirectorySourceProvider::DirectorySourceProvider(SourceProviderId id, const std::string &root,
                                                 std::string uri_prefix)
    : SourceProvider(std::move(id), std::move(uri_prefix))
{
    if (root.empty() || root.front() != '/' || !ValidSourceUtf8(root)) {
        throw SourceError(SourceErrorCode::InvalidPath, "Directory root must be an absolute path");
    }
    root_ = std::make_shared<const Root>(root);
}

DirectorySourceProvider::~DirectorySourceProvider() = default;

std::uint64_t DirectorySourceProvider::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    return sizeof(DirectorySourceProvider) + sizeof(Root) + 2 * shared_bytes + IdentityBytes() +
           Text(root_->path);
}

std::string DirectorySourceProvider::ReadBytes(const std::string &path, std::size_t byte_limit,
                                               std::stop_token stop) const
{
    CheckSourceCancellation(stop);
    FileDescriptor parent(dup(root_->fd.Get()));
    int current = parent.Get();
    std::vector<std::unique_ptr<FileDescriptor>> ancestors;
    std::size_t start{};
    auto end = path.find('/');
    while (end != path.npos) {
        CheckSourceCancellation(stop);
        auto dir = std::make_unique<FileDescriptor>(
            openat(current, path.substr(start, end - start).c_str(),
                   O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        current = dir->Get();
        ancestors.push_back(std::move(dir));
        start = end + 1;
        end = path.find('/', start);
    }
    FileDescriptor file(openat(current, path.substr(start).c_str(),
                               O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    CheckContained(root_->fd.Get(), file.Get(), root_->path);
    struct stat before{};
    if (fstat(file.Get(), &before) || !S_ISREG(before.st_mode)) {
        throw SourceError(SourceErrorCode::Io, "Source must be a regular file");
    }
    if (before.st_size < 0 || static_cast<std::uint64_t>(before.st_size) > byte_limit) {
        throw SourceError(SourceErrorCode::Budget, "Source exceeds requested byte limit");
    }
    std::string bytes;
    bytes.reserve(before.st_size);
    std::array<char, 16384> chunk;
    for (;;) {
        CheckSourceCancellation(stop);
        const auto count = read(file.Get(), chunk.data(), chunk.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0) {
            throw SourceError(SourceErrorCode::Io, "Source read failed");
        }
        if (!count) {
            break;
        }
        if (static_cast<std::size_t>(count) > byte_limit - bytes.size()) {
            throw SourceError(SourceErrorCode::Budget, "Source grew beyond requested byte limit");
        }
        bytes.append(chunk.data(), count);
    }
    struct stat after{};
    if (fstat(file.Get(), &after) || !SameFile(before, after) ||
        static_cast<std::uint64_t>(after.st_size) != bytes.size()) {
        throw SourceError(SourceErrorCode::Changed, "Source changed during read");
    }
    CheckContained(root_->fd.Get(), file.Get(), root_->path);
    return bytes;
}
} // namespace prism::runtime
