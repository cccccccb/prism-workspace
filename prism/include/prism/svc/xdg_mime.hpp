#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace prism::svc {

// Detect canonical XDG MIME type via freedesktop shared-mime-info (g_content_type_*).
// Reads up to 4 KiB safely with O_NOFOLLOW when exists_on_disk is true so magic rules
// work for extensionless files and ambiguous suffixes; falls back to filename globs
// for not-yet-created targets (such as SaveFile).
std::string DetectXdgMimeType(const std::filesystem::path &path, bool is_directory,
                              bool exists_on_disk);

// Check XDG MIME alias/subclass hierarchy (e.g. "text/markdown" is-a "text/plain").
bool IsXdgMimeTypeA(std::string_view candidate_mime, std::string_view supertype_mime);

// Query the freedesktop generic icon name for a MIME type (e.g. "text-x-generic").
std::string XdgMimeGenericIconName(std::string_view mime_type);

} // namespace prism::svc
