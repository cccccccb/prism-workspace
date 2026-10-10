#pragma once
#include "prism/launch/package.hpp"
#include <nlohmann/json_fwd.hpp>

namespace prism::launch {
void ParsePackageFrontends(const nlohmann::json &, PackageFrontend &,
                           std::optional<PackageFrontend> &);
}
