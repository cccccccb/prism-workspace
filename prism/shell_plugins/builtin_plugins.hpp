#pragma once

#include "shell_plugin.hpp"

#include <memory>
#include <vector>

namespace prism::shell_plugins {

/// Construct the default set of independent session shell plugins.
std::vector<std::unique_ptr<IShellPlugin>> CreateBuiltinPlugins();

} // namespace prism::shell_plugins
