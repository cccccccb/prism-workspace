#pragma once

#include "prism/contracts/layout_template.hpp"

#include <filesystem>
#include <optional>

namespace prism::contracts {

std::optional<LayoutTemplateCatalog> LoadLayoutTemplateCatalog(const std::filesystem::path &path);

// Resolves XDG user override -> installed system share -> source tree fallback.
LayoutTemplateCatalog LoadDefaultLayoutTemplateCatalog();

} // namespace prism::contracts
