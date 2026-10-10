#pragma once

#include "prism/runtime/frontend_task.hpp"
#include <filesystem>

namespace prism::sdk {
enum class SharedPanel { Feedback, Task, File };

// Trusted system resources, separate from authored application source catalogs.
// No source I/O; provider creation and path validation happen after admission.
runtime::FrontendTaskRequest SharedPanelFrontendRequest(const std::filesystem::path &, SharedPanel);
std::filesystem::path DefaultSharedUiRoot();
} // namespace prism::sdk
