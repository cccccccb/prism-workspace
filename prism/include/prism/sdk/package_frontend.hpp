#pragma once
#include "prism/launch/package.hpp"
#include "prism/runtime/frontend_task.hpp"

namespace prism::sdk {
// Pure mapping: paths stay package bounded and are resolved on admitted workers.
runtime::FrontendTaskRequest PackageFrontendRequest(const launch::AppPackage &,
                                                    const launch::PackageFrontend &,
                                                    std::string role);
} // namespace prism::sdk
