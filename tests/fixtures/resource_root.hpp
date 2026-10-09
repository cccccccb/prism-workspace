#pragma once

#include <filesystem>

namespace prism::tests {

// Keep test resources beside the build/deployment, with the same layout used
// by DefaultThemeRoot(). Never fall back to a source checkout on the target.
inline std::filesystem::path ResourceRoot()
{
    const auto executable = std::filesystem::canonical("/proc/self/exe");
    return executable.parent_path().parent_path() / "share/prism";
}

} // namespace prism::tests
