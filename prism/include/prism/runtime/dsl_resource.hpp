#pragma once

#include "prism/runtime/dsl_module.hpp"
#include "prism/runtime/resource_reference.hpp"

namespace prism::runtime {

// A resolved address owns its provider, never an AST or a renderer object.
struct ResourceLocation {
    ModuleId module;
    std::shared_ptr<const SourceProvider> provider;
    std::string path;
};

// Immutable routing context. Mounts come only from the frozen module index and the
// explicit application definition. Resolution grants only direct declared dependencies.
class ResourceContext {
public:
    ResourceContext(ModuleIndexLease index, ApplicationModule application);
    ResourceLocation Resolve(const ModuleId &from, std::string_view source_path,
                             std::string_view uri) const;
    ResourceLease Read(const ModuleId &from, std::string_view source_path, std::string_view uri,
                       std::size_t byte_limit, std::stop_token stop = {}) const;
    void Verify(const ResourceLease &resource, std::stop_token stop = {}) const;

private:
    const IndexedModule &Module(const ModuleId &) const;
    const IndexedModule &Authority(std::string_view) const;
    void VerifyManifest(const IndexedModule &, std::stop_token) const;
    ModuleIndexLease index_;
    IndexedModule application_;
};
} // namespace prism::runtime
