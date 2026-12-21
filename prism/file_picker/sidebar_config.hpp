#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace prism::file_picker {

struct XdgPlaceRuleDto {
    std::string token;
    std::string xdg_key;
    std::string fallback_subpath;
    std::string label;
    std::string icon{"folder"};
};

struct MountPolicyDto {
    std::string mountinfo_path{"/proc/self/mountinfo"};
    std::string by_label_dir{"/dev/disk/by-label"};
    std::string default_icon{"memory"};
    std::string network_icon{"wifi"};
    std::uint32_t max_devices{16};
    bool include_root{false};
    std::vector<std::string> allowed_fstypes;
    std::vector<std::string> excluded_mount_prefixes;
    std::vector<std::string> network_fstypes;
};

struct BookmarksPolicyDto {
    std::string default_icon{"folder"};
    bool import_gtk_bookmarks{true};
    std::uint32_t max_items{32};
};

struct SidebarConfigDto {
    std::vector<XdgPlaceRuleDto> xdg_places;
    MountPolicyDto mount_policy;
    BookmarksPolicyDto bookmarks;
};

struct BookmarkEntryDto {
    std::string path;
    std::string label;
    std::string icon;
};

struct BookmarksFileDto {
    std::vector<BookmarkEntryDto> items;
};

std::filesystem::path ResolveXdgConfigHome(const std::filesystem::path &home_dir);
std::filesystem::path ResolvePrismBookmarksPath(const std::filesystem::path &home_dir);
std::filesystem::path ResolveGtkBookmarksPath(const std::filesystem::path &home_dir);

SidebarConfigDto LoadSidebarConfig(const std::filesystem::path &system_config_path,
                                   const std::filesystem::path &home_dir);

std::vector<BookmarkEntryDto> LoadPrismBookmarks(const std::filesystem::path &bookmarks_path);
bool SavePrismBookmarks(const std::filesystem::path &bookmarks_path,
                        const std::vector<BookmarkEntryDto> &items);
std::vector<BookmarkEntryDto> LoadGtkBookmarksReadOnly(const std::filesystem::path &gtk_path);

} // namespace prism::file_picker
