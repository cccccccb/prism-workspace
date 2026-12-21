#include "sidebar_config.hpp"

#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <unistd.h>

namespace prism::file_picker {

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(XdgPlaceRuleDto, token, xdg_key, fallback_subpath,
                                                label, icon)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MountPolicyDto, mountinfo_path, by_label_dir,
                                                default_icon, network_icon, max_devices,
                                                include_root, allowed_fstypes,
                                                excluded_mount_prefixes, network_fstypes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BookmarksPolicyDto, default_icon,
                                                import_gtk_bookmarks, max_items)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SidebarConfigDto, xdg_places, mount_policy,
                                                bookmarks)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BookmarkEntryDto, path, label, icon)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BookmarksFileDto, items)

namespace {

bool ParseConfigFile(const std::filesystem::path &path, SidebarConfigDto &out)
{
    std::error_code ec;
    if (path.empty() || !std::filesystem::is_regular_file(path, ec)) {
        return false;
    }

    std::ifstream in(path);
    if (!in) {
        return false;
    }

    const auto parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return false;
    }

    try {
        out = parsed.get<SidebarConfigDto>();
        return true;
    } catch (...) {
        return false;
    }
}

int HexNibble(char ch) noexcept
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

std::string PercentDecode(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%' && i + 2U < input.size()) {
            const int hi = HexNibble(input[i + 1U]);
            const int lo = HexNibble(input[i + 2U]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2U;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

} // namespace

std::filesystem::path ResolveXdgConfigHome(const std::filesystem::path &home_dir)
{
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg != '\0') {
        return std::filesystem::path(xdg);
    }
    return home_dir / ".config";
}

std::filesystem::path ResolvePrismBookmarksPath(const std::filesystem::path &home_dir)
{
    return ResolveXdgConfigHome(home_dir) / "prism/file_picker_bookmarks.json";
}

std::filesystem::path ResolveGtkBookmarksPath(const std::filesystem::path &home_dir)
{
    return ResolveXdgConfigHome(home_dir) / "gtk-3.0/bookmarks";
}

SidebarConfigDto LoadSidebarConfig(const std::filesystem::path &system_config_path,
                                   const std::filesystem::path &home_dir)
{
    SidebarConfigDto cfg;
    const std::filesystem::path user_override =
        ResolveXdgConfigHome(home_dir) / "prism/file_picker/sidebar.json";

    if (ParseConfigFile(user_override, cfg)) {
        return cfg;
    }
    if (ParseConfigFile(system_config_path, cfg)) {
        return cfg;
    }

    // Minimal safe fallback if sidebar.json is absent in a stripped environment.
    cfg.xdg_places.push_back({"home", "HOME", "", "Home", "folder"});
    return cfg;
}

std::vector<BookmarkEntryDto> LoadPrismBookmarks(const std::filesystem::path &bookmarks_path)
{
    std::error_code ec;
    if (bookmarks_path.empty() || !std::filesystem::is_regular_file(bookmarks_path, ec)) {
        return {};
    }

    std::ifstream in(bookmarks_path);
    if (!in) {
        return {};
    }

    const auto parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return {};
    }

    try {
        return parsed.get<BookmarksFileDto>().items;
    } catch (...) {
        return {};
    }
}

bool SavePrismBookmarks(const std::filesystem::path &bookmarks_path,
                        const std::vector<BookmarkEntryDto> &items)
{
    if (bookmarks_path.empty()) {
        return false;
    }

    std::error_code ec;
    if (bookmarks_path.has_parent_path()) {
        std::filesystem::create_directories(bookmarks_path.parent_path(), ec);
        if (ec) {
            return false;
        }
    }

    const std::filesystem::path tmp_path =
        bookmarks_path.string() + ".tmp." + std::to_string(::getpid());
    {
        std::ofstream out(tmp_path, std::ios::trunc);
        if (!out) {
            return false;
        }
        const BookmarksFileDto doc{items};
        out << nlohmann::json(doc).dump(2) << "\n";
        out.flush();
        if (!out) {
            std::filesystem::remove(tmp_path, ec);
            return false;
        }
    }

    std::filesystem::rename(tmp_path, bookmarks_path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    return true;
}

std::vector<BookmarkEntryDto> LoadGtkBookmarksReadOnly(const std::filesystem::path &gtk_path)
{
    std::vector<BookmarkEntryDto> out;
    std::error_code ec;
    if (gtk_path.empty() || !std::filesystem::is_regular_file(gtk_path, ec)) {
        return out;
    }

    std::ifstream in(gtk_path);
    if (!in) {
        return out;
    }

    constexpr std::string_view kFileScheme = "file://";
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }

        const std::size_t space = line.find(' ');
        const std::string_view uri = space == std::string::npos
                                         ? std::string_view(line)
                                         : std::string_view(line).substr(0, space);
        std::string custom_label =
            space == std::string::npos ? std::string{} : line.substr(space + 1U);

        if (!uri.starts_with(kFileScheme)) {
            continue;
        }

        const std::string decoded = PercentDecode(uri.substr(kFileScheme.size()));
        if (decoded.empty() || decoded.front() != '/') {
            continue;
        }

        BookmarkEntryDto entry;
        entry.path = decoded;
        entry.label = std::move(custom_label);
        out.push_back(std::move(entry));
    }
    return out;
}

} // namespace prism::file_picker
