#include "file_chooser_model.hpp"
#include "file_chooser_helpers.hpp"
#include "sidebar_providers.hpp"

#include "prism/svc/xdg_mime.hpp"

#include <algorithm>
#include <ctime>
#include <fnmatch.h>
#include <sys/stat.h>

namespace prism::portal {

FileChooserModel::FileChooserModel(const proto::file_chooser::DispatchEvent &event,
                                   SidebarRegistry &sidebar)
    : sidebar_(sidebar), mode_(static_cast<proto::file_chooser::Mode>(event.request.mode)),
      title_(event.request.title.empty() ? DefaultTitleForMode(mode_) : event.request.title),
      accept_label_(event.request.accept_label.empty() ? DefaultAcceptLabel(mode_)
                                                       : event.request.accept_label),
      max_items_(mode_ == proto::file_chooser::Mode::OpenFiles
                     ? std::clamp<std::uint32_t>(event.request.max_items, 1U, 64U)
                     : 1U),
      home_dir_(ResolveHomeDirectory()), save_filename_(event.request.suggested_name)
{
    SyncSidebarSections();
    InitFilters(event.request.filters);
    current_dir_ = sidebar_.ResolveInitialDirectory(event.request.initial_dir_token,
                                                    event.resolved_initial_dir, home_dir_);
    ReloadDirectory();
    RebuildBreadcrumbs();
    UpdateActivePlaceHighlight();
    ReevaluateOverwriteState();
}

void FileChooserModel::SyncSidebarSections()
{
    places_ = sidebar_.CollectBySection(SidebarSection::Places);
    pinned_ = sidebar_.CollectBySection(SidebarSection::Pinned);
    devices_ = sidebar_.CollectBySection(SidebarSection::Devices);
}

void FileChooserModel::RefreshSidebar()
{
    SyncSidebarSections();

    std::error_code ec;
    if (!current_dir_.empty() && !std::filesystem::is_directory(current_dir_, ec)) {
        current_dir_ = home_dir_;
        selected_paths_.clear();
        focused_entry_id_ = 0;
        inline_error_ = "Volume was unmounted; returned to Home";
        ReloadDirectory();
        RebuildBreadcrumbs();
        ReevaluateOverwriteState();
    }

    UpdateActivePlaceHighlight();
}

void FileChooserModel::InitFilters(const std::vector<proto::file_chooser::FileFilter> &raw_filters)
{
    filters_.clear();
    std::int64_t next_id = 1;
    bool has_all_files = false;
    for (const auto &filter : raw_filters) {
        if (filter.globs.empty() && filter.mime_types.empty()) {
            has_all_files = true;
        }
        for (const auto &g : filter.globs) {
            if (g == "*" || g == "*.*") {
                has_all_files = true;
            }
        }
        const std::string label = filter.label.empty() ? "Filtered Files" : filter.label;
        filters_.push_back({next_id++, label, filter, false});
    }

    if (!has_all_files) {
        proto::file_chooser::FileFilter all;
        all.label = "All Files (*)";
        filters_.push_back({next_id++, all.label, std::move(all), false});
    }

    if (!filters_.empty()) {
        filters_.front().active = true;
        active_filter_id_ = filters_.front().id;
    }
}

void FileChooserModel::NavigateTo(const std::filesystem::path &dir)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        inline_error_ = "Folder is not accessible";
        return;
    }

    const auto canon = std::filesystem::weakly_canonical(dir, ec);
    current_dir_ = ec ? dir : canon;
    selected_paths_.clear();
    focused_entry_id_ = 0;
    inline_error_.clear();
    show_new_folder_ = false;
    ReloadDirectory();
    RebuildBreadcrumbs();
    UpdateActivePlaceHighlight();
    ReevaluateOverwriteState();
}

void FileChooserModel::NavigateUp()
{
    if (current_dir_.has_parent_path() && current_dir_.parent_path() != current_dir_) {
        NavigateTo(current_dir_.parent_path());
    }
}

void FileChooserModel::SelectPlace(std::int64_t place_id)
{
    for (const auto &place : places_) {
        if (place.id == place_id) {
            NavigateTo(place.path);
            return;
        }
    }
    for (const auto &pin : pinned_) {
        if (pin.id == place_id) {
            NavigateTo(pin.path);
            return;
        }
    }
    for (const auto &dev : devices_) {
        if (dev.id == place_id) {
            NavigateTo(dev.path);
            return;
        }
    }
}

bool FileChooserModel::IsCurrentDirectoryPinned() const
{
    const auto *provider = dynamic_cast<const UserBookmarksProvider *>(
        sidebar_.FindProvider(kUserBookmarksProviderId));
    return provider && provider->IsPinned(current_dir_);
}

bool FileChooserModel::PinCurrentDirectory(std::string_view custom_label)
{
    auto *provider =
        dynamic_cast<UserBookmarksProvider *>(sidebar_.FindProvider(kUserBookmarksProviderId));
    if (!provider || !provider->PinDirectory(current_dir_, custom_label)) {
        return false;
    }
    SyncSidebarSections();
    UpdateActivePlaceHighlight();
    return true;
}

bool FileChooserModel::UnpinCurrentDirectory()
{
    auto *provider =
        dynamic_cast<UserBookmarksProvider *>(sidebar_.FindProvider(kUserBookmarksProviderId));
    if (!provider || !provider->UnpinDirectory(current_dir_)) {
        return false;
    }
    SyncSidebarSections();
    UpdateActivePlaceHighlight();
    return true;
}

bool FileChooserModel::TogglePinCurrentDirectory()
{
    return IsCurrentDirectoryPinned() ? UnpinCurrentDirectory() : PinCurrentDirectory();
}

bool FileChooserModel::UnpinPlaceById(std::int64_t place_id)
{
    auto *provider =
        dynamic_cast<UserBookmarksProvider *>(sidebar_.FindProvider(kUserBookmarksProviderId));
    if (!provider) {
        return false;
    }
    for (const auto &pin : pinned_) {
        if (pin.id == place_id && pin.removable) {
            if (!provider->UnpinDirectory(pin.path)) {
                return false;
            }
            SyncSidebarSections();
            UpdateActivePlaceHighlight();
            return true;
        }
    }
    return false;
}

void FileChooserModel::SelectCrumb(std::int64_t crumb_id)
{
    for (const auto &crumb : breadcrumbs_) {
        if (crumb.id == crumb_id) {
            NavigateTo(crumb.path);
            return;
        }
    }
}

void FileChooserModel::SetSearchQuery(std::string_view query)
{
    search_query_ = std::string(query);
    ReloadDirectory();
}

void FileChooserModel::SetSaveFilename(std::string_view filename)
{
    save_filename_ = std::string(filename);
    inline_error_.clear();
    ReevaluateOverwriteState();
}

void FileChooserModel::SelectFilter(std::int64_t filter_id)
{
    active_filter_id_ = filter_id;
    for (auto &f : filters_) {
        f.active = (f.id == filter_id);
    }
    ReloadDirectory();
}

void FileChooserModel::ToggleHidden()
{
    show_hidden_ = !show_hidden_;
    ReloadDirectory();
}

void FileChooserModel::ToggleNewFolderBar()
{
    show_new_folder_ = !show_new_folder_;
    new_folder_name_.clear();
    inline_error_.clear();
}

void FileChooserModel::CloseNewFolderBar()
{
    show_new_folder_ = false;
    new_folder_name_.clear();
    inline_error_.clear();
}

void FileChooserModel::SetNewFolderName(std::string_view name)
{
    new_folder_name_ = std::string(name);
    inline_error_.clear();
}

bool FileChooserModel::CreateNewFolder()
{
    if (!ValidFolderName(new_folder_name_)) {
        inline_error_ = "Invalid folder name";
        return false;
    }

    const std::filesystem::path target = current_dir_ / new_folder_name_;
    std::error_code ec;
    if (std::filesystem::exists(target, ec)) {
        inline_error_ = "A file or folder with that name already exists";
        return false;
    }
    if (!std::filesystem::create_directory(target, ec) || ec) {
        inline_error_ = "Unable to create folder here";
        return false;
    }

    show_new_folder_ = false;
    new_folder_name_.clear();
    NavigateTo(target);
    return true;
}

bool FileChooserModel::ClickEntry(std::int64_t entry_id, bool double_click, bool toggle_multi)
{
    const FileEntryItem *entry = FindEntry(entry_id);
    if (!entry) {
        return false;
    }

    if (entry->is_directory) {
        if (double_click || !IsFolderMode()) {
            NavigateTo(entry->full_path);
            return false;
        }
        selected_paths_.clear();
        selected_paths_.insert(entry->full_path);
        focused_entry_id_ = entry_id;
        for (auto &item : entries_) {
            item.selected = (item.id == entry_id);
        }
        return false;
    }

    if (IsFolderMode()) {
        return false;
    }

    if (IsSaveMode()) {
        save_filename_ = entry->name;
        selected_paths_.clear();
        selected_paths_.insert(entry->full_path);
        focused_entry_id_ = entry_id;
        for (auto &item : entries_) {
            item.selected = (item.id == entry_id);
        }
        ReevaluateOverwriteState();
        return false;
    }

    if (IsMultiMode() && toggle_multi) {
        if (selected_paths_.contains(entry->full_path)) {
            selected_paths_.erase(entry->full_path);
        } else if (selected_paths_.size() < max_items_) {
            selected_paths_.insert(entry->full_path);
        }
    } else {
        selected_paths_.clear();
        selected_paths_.insert(entry->full_path);
    }

    focused_entry_id_ = entry_id;
    for (auto &item : entries_) {
        item.selected = selected_paths_.contains(item.full_path);
    }
    return double_click && mode_ == proto::file_chooser::Mode::OpenFile;
}

void FileChooserModel::MoveSelection(int delta)
{
    if (entries_.empty()) {
        return;
    }

    std::size_t idx = 0;
    bool found = false;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].id == focused_entry_id_) {
            idx = i;
            found = true;
            break;
        }
    }

    if (!found) {
        idx = delta >= 0 ? 0U : entries_.size() - 1U;
    } else {
        const int next = std::clamp<int>(static_cast<int>(idx) + delta, 0,
                                         static_cast<int>(entries_.size()) - 1);
        idx = static_cast<std::size_t>(next);
    }

    const auto &target = entries_[idx];
    focused_entry_id_ = target.id;
    selected_paths_.clear();
    if (!target.is_directory || IsFolderMode()) {
        selected_paths_.insert(target.full_path);
    }
    if (IsSaveMode() && !target.is_directory) {
        save_filename_ = target.name;
        ReevaluateOverwriteState();
    }
    for (auto &item : entries_) {
        item.selected = (item.id == focused_entry_id_);
    }
}

bool FileChooserModel::ActivateSelected()
{
    if (show_new_folder_) {
        CreateNewFolder();
        return false;
    }

    if (const FileEntryItem *focused = FindEntry(focused_entry_id_)) {
        if (focused->is_directory && !IsFolderMode()) {
            NavigateTo(focused->full_path);
            return false;
        }
    }
    return CanConfirm();
}

bool FileChooserModel::CanConfirm() const noexcept
{
    if (IsFolderMode()) {
        return !current_dir_.empty();
    }
    if (IsSaveMode()) {
        return ValidFolderName(save_filename_);
    }
    return !selected_paths_.empty();
}

std::vector<std::string> FileChooserModel::BuildSelectedPaths() const
{
    std::vector<std::string> out;
    if (IsFolderMode()) {
        if (!selected_paths_.empty()) {
            out.push_back(selected_paths_.begin()->string());
        } else if (!current_dir_.empty()) {
            out.push_back(current_dir_.string());
        }
        return out;
    }

    if (IsSaveMode()) {
        if (ValidFolderName(save_filename_)) {
            out.push_back((current_dir_ / save_filename_).string());
        }
        return out;
    }

    out.reserve(selected_paths_.size());
    for (const auto &path : selected_paths_) {
        out.push_back(path.string());
    }
    return out;
}

std::string FileChooserModel::PrimaryActionLabel() const
{
    if (IsSaveMode() && overwrite_warning_) {
        return "Replace";
    }
    return accept_label_;
}

std::string FileChooserModel::SelectionSummary() const
{
    if (IsFolderMode()) {
        return current_dir_.filename().empty() ? current_dir_.string()
                                               : current_dir_.filename().string();
    }
    if (IsSaveMode()) {
        return ValidFolderName(save_filename_) ? save_filename_ : "Enter file name";
    }
    if (selected_paths_.empty()) {
        return "No file selected";
    }
    if (selected_paths_.size() == 1U) {
        return "1 file selected";
    }
    return std::to_string(selected_paths_.size()) + " files selected";
}

std::string FileChooserModel::ActiveFilterLabel() const
{
    for (const auto &f : filters_) {
        if (f.id == active_filter_id_) {
            return f.label;
        }
    }
    return "All Files (*)";
}

void FileChooserModel::ReloadDirectory()
{
    entries_.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(current_dir_, ec)) {
        return;
    }

    const std::time_t now_t = std::time(nullptr);
    std::tm today_tm{};
    ::localtime_r(&now_t, &today_tm);

    struct RawEntry {
        std::string name;
        std::string sort_key;
        std::filesystem::path full_path;
        bool is_directory{false};
        std::uint64_t size_bytes{0};
        std::time_t mtime{0};
    };

    std::vector<RawEntry> raw;
    for (const auto &dir_ent : std::filesystem::directory_iterator(
             current_dir_, std::filesystem::directory_options::skip_permission_denied, ec)) {
        const std::string name = dir_ent.path().filename().string();
        if (name.empty() || (!show_hidden_ && name.front() == '.')) {
            continue;
        }
        if (!MatchesSearch(name)) {
            continue;
        }

        struct stat st{};
        if (::stat(dir_ent.path().c_str(), &st) != 0) {
            continue;
        }
        const bool is_dir = S_ISDIR(st.st_mode);
        if (!is_dir && !S_ISREG(st.st_mode)) {
            continue;
        }
        if (!is_dir && IsFolderMode()) {
            continue;
        }
        if (!is_dir && !MatchesActiveFilter(dir_ent.path())) {
            continue;
        }

        RawEntry item;
        item.name = name;
        item.sort_key = ToLowerAscii(name);
        item.full_path = dir_ent.path();
        item.is_directory = is_dir;
        item.size_bytes = (!is_dir && st.st_size > 0) ? static_cast<std::uint64_t>(st.st_size) : 0U;
        item.mtime = st.st_mtime;
        raw.push_back(std::move(item));
    }

    std::sort(raw.begin(), raw.end(), [](const RawEntry &a, const RawEntry &b) {
        if (a.is_directory != b.is_directory) {
            return a.is_directory > b.is_directory;
        }
        return a.sort_key < b.sort_key;
    });

    std::int64_t next_id = 1;
    entries_.reserve(raw.size());
    for (const auto &r : raw) {
        FileEntryItem item;
        item.id = next_id++;
        item.name = r.name;
        item.full_path = r.full_path;
        item.is_directory = r.is_directory;
        item.size_text = r.is_directory ? "--" : FormatByteSize(r.size_bytes);
        item.mtime_text = FormatModTime(r.mtime, today_tm);
        item.icon_name = IconForEntry(r.full_path, r.is_directory);
        item.selected = selected_paths_.contains(r.full_path);
        entries_.push_back(std::move(item));
    }
}

void FileChooserModel::RebuildBreadcrumbs()
{
    breadcrumbs_.clear();
    std::int64_t next_id = 1;

    const std::string cur_str = current_dir_.string();
    const std::string home_str = home_dir_.string();
    const bool under_home =
        !home_str.empty() && (cur_str == home_str ||
                              (cur_str.starts_with(home_str) && cur_str.size() > home_str.size() &&
                               cur_str[home_str.size()] == '/'));

    std::filesystem::path accum;
    if (under_home) {
        accum = home_dir_;
        breadcrumbs_.push_back({next_id++, "Home", accum, false});
        if (cur_str.size() > home_str.size()) {
            const std::filesystem::path rel = current_dir_.lexically_relative(home_dir_);
            for (const auto &part : rel) {
                accum /= part;
                breadcrumbs_.push_back({next_id++, part.string(), accum, false});
            }
        }
    } else {
        accum = "/";
        breadcrumbs_.push_back({next_id++, "/", accum, false});
        for (const auto &part : current_dir_) {
            if (part == "/" || part.empty()) {
                continue;
            }
            accum /= part;
            breadcrumbs_.push_back({next_id++, part.string(), accum, false});
        }
    }

    if (!breadcrumbs_.empty()) {
        breadcrumbs_.back().is_last = true;
    }
    for (auto &crumb : breadcrumbs_) {
        crumb.pill_width =
            std::clamp<double>(static_cast<double>(crumb.label.size()) * 7.6 + 16.0, 36.0, 148.0);
    }
}

void FileChooserModel::UpdateActivePlaceHighlight()
{
    for (auto &place : places_) {
        place.active = (place.path == current_dir_);
    }
    for (auto &pin : pinned_) {
        pin.active = (pin.path == current_dir_);
    }
    for (auto &dev : devices_) {
        dev.active = (dev.path == current_dir_);
    }
}

void FileChooserModel::ReevaluateOverwriteState()
{
    overwrite_warning_ = false;
    overwrite_message_.clear();
    if (!IsSaveMode() || !ValidFolderName(save_filename_)) {
        return;
    }

    const std::filesystem::path candidate = current_dir_ / save_filename_;
    std::error_code ec;
    if (std::filesystem::is_regular_file(candidate, ec)) {
        overwrite_warning_ = true;
        const std::string dir_label = current_dir_.filename().empty()
                                          ? current_dir_.string()
                                          : current_dir_.filename().string();
        overwrite_message_ = "\"" + save_filename_ + "\" already exists in " + dir_label +
                             ". Saving will replace the existing file.";
    }
}

bool FileChooserModel::MatchesActiveFilter(const std::filesystem::path &path) const
{
    const FilterOptionItem *active = nullptr;
    for (const auto &f : filters_) {
        if (f.id == active_filter_id_) {
            active = &f;
            break;
        }
    }
    if (!active || (active->filter.globs.empty() && active->filter.mime_types.empty())) {
        return true;
    }

    const std::string filename = path.filename().string();
    for (const auto &glob : active->filter.globs) {
        if (glob == "*" || glob == "*.*" ||
            ::fnmatch(glob.c_str(), filename.c_str(), FNM_CASEFOLD) == 0) {
            return true;
        }
    }

    if (!active->filter.mime_types.empty()) {
        const std::string detected = svc::DetectXdgMimeType(path, false, true);
        for (const auto &wanted : active->filter.mime_types) {
            if (detected == wanted || svc::IsXdgMimeTypeA(detected, wanted)) {
                return true;
            }
        }
    }
    return false;
}

bool FileChooserModel::MatchesSearch(std::string_view name) const
{
    if (search_query_.empty()) {
        return true;
    }
    return ToLowerAscii(name).find(ToLowerAscii(search_query_)) != std::string::npos;
}

const FileEntryItem *FileChooserModel::FindEntry(std::int64_t entry_id) const noexcept
{
    for (const auto &item : entries_) {
        if (item.id == entry_id) {
            return &item;
        }
    }
    return nullptr;
}

} // namespace prism::portal
