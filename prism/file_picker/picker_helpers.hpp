#pragma once

#include "prism/protocols/file_chooser.hpp"

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>

namespace prism::file_picker {

std::filesystem::path ResolveHomeDirectory();
std::string ToLowerAscii(std::string_view input);
bool ValidFolderName(std::string_view name) noexcept;
std::string DefaultTitleForMode(proto::file_chooser::Mode mode);
std::string DefaultAcceptLabel(proto::file_chooser::Mode mode);
std::string FormatByteSize(std::uint64_t bytes);
std::string FormatModTime(std::time_t mtime, const std::tm &today_tm);
std::string IconForEntry(const std::filesystem::path &path, bool is_directory);

} // namespace prism::file_picker
