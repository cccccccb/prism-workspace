#pragma once

#include "sidebar_provider.hpp"

#include "prism/protocols/file_chooser.hpp"

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace prism::portal {

struct CrumbItem {
    std::int64_t id{0};
    std::string label;
    std::filesystem::path path;
    bool is_last{false};
    double pill_width{44.0};
};

struct FileEntryItem {
    std::int64_t id{0};
    std::string name;
    std::filesystem::path full_path;
    std::string size_text;
    std::string mtime_text;
    std::string icon_name;
    bool is_directory{false};
    bool selected{false};
};

struct FilterOptionItem {
    std::int64_t id{0};
    std::string label;
    proto::file_chooser::FileFilter filter;
    bool active{false};
};

class FileChooserModel {
public:
    FileChooserModel(const proto::file_chooser::Open &request,
                     std::string_view resolved_initial_dir, SidebarRegistry &sidebar);

    void RefreshSidebar();
    void NavigateTo(const std::filesystem::path &dir);
    void NavigateUp();
    void SelectPlace(std::int64_t place_id);
    void SelectCrumb(std::int64_t crumb_id);
    void SetSearchQuery(std::string_view query);
    void SetSaveFilename(std::string_view filename);
    void SelectFilter(std::int64_t filter_id);
    void ToggleHidden();

    bool IsCurrentDirectoryPinned() const;
    bool PinCurrentDirectory(std::string_view custom_label = {});
    bool UnpinCurrentDirectory();
    bool TogglePinCurrentDirectory();
    bool UnpinPlaceById(std::int64_t place_id);

    void ToggleNewFolderBar();
    void CloseNewFolderBar();
    void SetNewFolderName(std::string_view name);
    bool CreateNewFolder();

    // Returns true if double-clicking an entry should confirm the dialog immediately.
    bool ClickEntry(std::int64_t entry_id, bool double_click, bool toggle_multi);
    void MoveSelection(int delta);
    bool ActivateSelected();

    bool CanConfirm() const noexcept;
    std::vector<std::string> BuildSelectedPaths() const;

    proto::file_chooser::Mode Mode() const noexcept
    {
        return mode_;
    }

    const std::string &Title() const noexcept
    {
        return title_;
    }

    std::string PrimaryActionLabel() const;
    std::string SelectionSummary() const;
    std::string ActiveFilterLabel() const;

    bool IsSaveMode() const noexcept
    {
        return mode_ == proto::file_chooser::Mode::SaveFile;
    }

    bool IsMultiMode() const noexcept
    {
        return mode_ == proto::file_chooser::Mode::OpenFiles;
    }

    bool IsFolderMode() const noexcept
    {
        return mode_ == proto::file_chooser::Mode::SelectFolder;
    }

    bool ShowOverwriteWarning() const noexcept
    {
        return overwrite_warning_;
    }

    const std::string &OverwriteMessage() const noexcept
    {
        return overwrite_message_;
    }

    bool ShowNewFolderBar() const noexcept
    {
        return show_new_folder_;
    }

    const std::string &NewFolderName() const noexcept
    {
        return new_folder_name_;
    }

    const std::string &InlineError() const noexcept
    {
        return inline_error_;
    }

    const std::string &SearchQuery() const noexcept
    {
        return search_query_;
    }

    const std::string &SaveFilename() const noexcept
    {
        return save_filename_;
    }

    bool ShowHidden() const noexcept
    {
        return show_hidden_;
    }

    const std::filesystem::path &CurrentDir() const noexcept
    {
        return current_dir_;
    }

    const std::vector<SidebarEntry> &Places() const noexcept
    {
        return places_;
    }

    const std::vector<SidebarEntry> &Pinned() const noexcept
    {
        return pinned_;
    }

    const std::vector<SidebarEntry> &Devices() const noexcept
    {
        return devices_;
    }

    const std::vector<CrumbItem> &Breadcrumbs() const noexcept
    {
        return breadcrumbs_;
    }

    const std::vector<FileEntryItem> &Entries() const noexcept
    {
        return entries_;
    }

    const std::vector<FilterOptionItem> &Filters() const noexcept
    {
        return filters_;
    }

private:
    void SyncSidebarSections();
    void InitFilters(const std::vector<proto::file_chooser::FileFilter> &raw_filters);
    void ReloadDirectory();
    void RebuildBreadcrumbs();
    void UpdateActivePlaceHighlight();
    void ReevaluateOverwriteState();
    bool MatchesActiveFilter(const std::filesystem::path &path) const;
    bool MatchesSearch(std::string_view name) const;
    const FileEntryItem *FindEntry(std::int64_t entry_id) const noexcept;

    SidebarRegistry &sidebar_;
    proto::file_chooser::Mode mode_{proto::file_chooser::Mode::OpenFile};
    std::string title_;
    std::string accept_label_;
    std::uint32_t max_items_{1};

    std::filesystem::path home_dir_;
    std::filesystem::path current_dir_;
    std::string search_query_;
    std::string save_filename_;
    bool show_hidden_{false};

    bool show_new_folder_{false};
    std::string new_folder_name_;
    std::string inline_error_;

    bool overwrite_warning_{false};
    std::string overwrite_message_;

    std::vector<SidebarEntry> places_;
    std::vector<SidebarEntry> pinned_;
    std::vector<SidebarEntry> devices_;
    std::vector<CrumbItem> breadcrumbs_;
    std::vector<FileEntryItem> entries_;
    std::vector<FilterOptionItem> filters_;
    std::int64_t active_filter_id_{0};

    std::int64_t focused_entry_id_{0};
    std::set<std::filesystem::path> selected_paths_;
};

} // namespace prism::portal
