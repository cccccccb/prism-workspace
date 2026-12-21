#include "picker_helpers.hpp"

#include "prism/svc/xdg_mime.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <pwd.h>
#include <unistd.h>

namespace prism::file_picker {

std::filesystem::path ResolveHomeDirectory()
{
    std::filesystem::path home = "/";
    if (const char *env = std::getenv("HOME"); env && *env != '\0') {
        home = std::filesystem::path(env);
    } else if (const passwd *pw = ::getpwuid(::getuid()); pw && pw->pw_dir && *pw->pw_dir != '\0') {
        home = std::filesystem::path(pw->pw_dir);
    }

    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(home, ec);
    return ec ? home : canon;
}

std::string ToLowerAscii(std::string_view input)
{
    std::string out(input);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

bool ValidFolderName(std::string_view name) noexcept
{
    return !name.empty() && name.size() <= 128U && name != "." && name != ".." &&
           name.find('/') == std::string_view::npos && name.find('\0') == std::string_view::npos;
}

std::string DefaultTitleForMode(proto::file_chooser::Mode mode)
{
    switch (mode) {
    case proto::file_chooser::Mode::OpenFile:
        return "Open File";
    case proto::file_chooser::Mode::OpenFiles:
        return "Open Files";
    case proto::file_chooser::Mode::SaveFile:
        return "Save File";
    case proto::file_chooser::Mode::SelectFolder:
        return "Select Folder";
    }
    return "Open File";
}

std::string DefaultAcceptLabel(proto::file_chooser::Mode mode)
{
    switch (mode) {
    case proto::file_chooser::Mode::OpenFile:
    case proto::file_chooser::Mode::OpenFiles:
        return "Open";
    case proto::file_chooser::Mode::SaveFile:
        return "Save";
    case proto::file_chooser::Mode::SelectFolder:
        return "Select Folder";
    }
    return "Open";
}

std::string FormatByteSize(std::uint64_t bytes)
{
    char buf[48]{};
    if (bytes < 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
        return buf;
    }
    if (bytes < 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
        return buf;
    }
    if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%.2f GB",
                  static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    return buf;
}

std::string FormatModTime(std::time_t mtime, const std::tm &today_tm)
{
    std::tm entry_tm{};
    if (!::localtime_r(&mtime, &entry_tm)) {
        return "--";
    }

    char buf[48]{};
    if (entry_tm.tm_year == today_tm.tm_year && entry_tm.tm_yday == today_tm.tm_yday) {
        std::strftime(buf, sizeof(buf), "Today, %H:%M", &entry_tm);
        return buf;
    }
    if (entry_tm.tm_year == today_tm.tm_year) {
        std::strftime(buf, sizeof(buf), "%b %d, %H:%M", &entry_tm);
        return buf;
    }
    std::strftime(buf, sizeof(buf), "%b %d, %Y", &entry_tm);
    return buf;
}

std::string IconForEntry(const std::filesystem::path &path, bool is_directory)
{
    if (is_directory) {
        return "folder";
    }

    const std::string mime = svc::DetectXdgMimeType(path, false, true);
    if (mime.starts_with("audio/")) {
        return "music";
    }
    if (mime.starts_with("video/")) {
        return "play";
    }
    if (mime.starts_with("image/")) {
        return "layers";
    }
    return "document";
}

} // namespace prism::file_picker
