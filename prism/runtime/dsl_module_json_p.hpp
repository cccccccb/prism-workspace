#pragma once
#include "prism/runtime/dsl_module.hpp"
#include <nlohmann/json.hpp>

namespace prism::runtime::module_detail {
using Json = nlohmann::json;
Json StrictJson(std::string_view text);
void Fields(const Json &json, std::initializer_list<std::string_view> names);
std::string String(const Json &json);
void Require(bool condition, std::string message);
bool Identifier(std::string_view text);
bool ModuleName(std::string_view text);
std::string ParentPath(std::string_view path);
std::string JoinPath(std::string_view root, std::string_view relative);
} // namespace prism::runtime::module_detail

namespace prism::runtime {
void to_json(module_detail::Json &json, const ModuleResourceMount &value);
void from_json(const module_detail::Json &json, ModuleResourceMount &value);
void to_json(module_detail::Json &json, const SourceMetadata &value);
void from_json(const module_detail::Json &json, SourceMetadata &value);
} // namespace prism::runtime
