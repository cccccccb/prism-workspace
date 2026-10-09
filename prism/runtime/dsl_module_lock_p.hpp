#pragma once
#include "dsl_module_json_p.hpp"
#include "prism/runtime/dsl_module_lock.hpp"

namespace prism::runtime {
void to_json(module_detail::Json &json, const LockedModule &value);
void from_json(const module_detail::Json &json, LockedModule &value);
void to_json(module_detail::Json &json, const LockedExport &value);
void from_json(const module_detail::Json &json, LockedExport &value);
void to_json(module_detail::Json &json, const LockedSource &value);
void from_json(const module_detail::Json &json, LockedSource &value);
void to_json(module_detail::Json &json, const LockedImport &value);
void from_json(const module_detail::Json &json, LockedImport &value);
void to_json(module_detail::Json &json, const LockedEntry &value);
void from_json(const module_detail::Json &json, LockedEntry &value);
void to_json(module_detail::Json &json, const LockedResource &value);
void from_json(const module_detail::Json &json, LockedResource &value);
void to_json(module_detail::Json &json, const ModuleContentLock &value);
void from_json(const module_detail::Json &json, ModuleContentLock &value);

namespace module_detail {
void ValidateLock(const ModuleContentLock &lock);
void FillImplementationDigests(ModuleContentLock &lock);
} // namespace module_detail
} // namespace prism::runtime
