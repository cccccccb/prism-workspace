#include "prism/svc/xdg_mime.hpp"
#include "prism/svc/transport.hpp"

#include <array>
#include <cerrno>
#include <fcntl.h>
#include <gio/gio.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace prism::svc {

namespace {

constexpr std::size_t kMagicSniffBytes = 4096U;

struct GFreeDeleter {
    void operator()(gchar *ptr) const noexcept
    {
        if (ptr) {
            g_free(ptr);
        }
    }
};

using GCharPtr = std::unique_ptr<gchar, GFreeDeleter>;

std::size_t ReadSampleNoFollow(const std::filesystem::path &path,
                               std::array<guchar, kMagicSniffBytes> &out) noexcept
{
    ScopedFd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (!fd) {
        return 0U;
    }

    struct stat st{};
    if (::fstat(fd.Get(), &st) != 0 || !S_ISREG(st.st_mode)) {
        return 0U;
    }

    std::size_t total = 0U;
    while (total < out.size()) {
        const ssize_t n = ::read(fd.Get(), out.data() + total, out.size() - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (n == 0) {
            break;
        }
        total += static_cast<std::size_t>(n);
    }
    return total;
}

} // namespace

std::string DetectXdgMimeType(const std::filesystem::path &path, bool is_directory,
                              bool exists_on_disk)
{
    if (is_directory) {
        return "inode/directory";
    }

    const std::string filename = path.filename().string();
    const gchar *name_arg = filename.empty() ? nullptr : filename.c_str();

    std::array<guchar, kMagicSniffBytes> sample{};
    std::size_t sample_len = 0U;
    const guchar *sample_ptr = nullptr;
    if (exists_on_disk) {
        sample_len = ReadSampleNoFollow(path, sample);
        if (sample_len > 0U) {
            sample_ptr = sample.data();
        }
    }

    gboolean result_uncertain = FALSE;
    const GCharPtr content_type(
        g_content_type_guess(name_arg, sample_ptr, sample_len, &result_uncertain));
    if (!content_type) {
        return "application/octet-stream";
    }

    const GCharPtr mime(g_content_type_get_mime_type(content_type.get()));
    if (!mime || mime.get()[0] == '\0') {
        return "application/octet-stream";
    }

    return std::string(mime.get());
}

bool IsXdgMimeTypeA(std::string_view candidate_mime, std::string_view supertype_mime)
{
    if (candidate_mime.empty() || supertype_mime.empty()) {
        return false;
    }

    const std::string cand_str(candidate_mime);
    const std::string super_str(supertype_mime);
    const GCharPtr cand_ct(g_content_type_from_mime_type(cand_str.c_str()));
    const GCharPtr super_ct(g_content_type_from_mime_type(super_str.c_str()));
    if (!cand_ct || !super_ct) {
        return false;
    }

    return g_content_type_is_a(cand_ct.get(), super_ct.get()) != FALSE;
}

std::string XdgMimeGenericIconName(std::string_view mime_type)
{
    if (mime_type.empty()) {
        return {};
    }

    const std::string mime_str(mime_type);
    const GCharPtr ct(g_content_type_from_mime_type(mime_str.c_str()));
    if (!ct) {
        return {};
    }

    const GCharPtr icon(g_content_type_get_generic_icon_name(ct.get()));
    return icon ? std::string(icon.get()) : std::string{};
}

} // namespace prism::svc
