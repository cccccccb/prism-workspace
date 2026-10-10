#pragma once
#include "prism/runtime/dsl_module.hpp"

namespace prism::runtime {
struct LockedExport {
    std::string name;
    ModuleSymbolKind kind;
    std::string path;
    std::string symbol;
    std::uint64_t native_symbol{};
    bool operator==(const LockedExport &) const = default;
};

struct LockedModule {
    ModuleId id;
    bool native{};
    SourceProviderId provider;
    std::string root;
    ContentDigest definition;
    ContentDigest implementation;
    std::vector<ModuleId> dependencies;
    std::vector<LockedExport> exports;
    std::vector<ModuleResourceMount> resources;
    bool operator==(const LockedModule &) const = default;
};

struct LockedSource {
    ModuleId module;
    SourceProviderId provider;
    std::string path;
    std::string uri;
    ContentDigest content;
    SourceMetadata metadata{};
    bool operator==(const LockedSource &) const = default;
};

struct LockedImport {
    ModuleId from_module;
    std::string from_path;
    std::string alias;
    ModuleId to_module;
    std::string to_path;
    SyntaxImportKind kind{SyntaxImportKind::Module};
    bool operator==(const LockedImport &) const = default;
};

struct LockedResource {
    ModuleId module;
    SourceProviderId provider;
    std::string path;
    ContentDigest content;
    std::uint64_t byte_size{};
    ResourceKind kind{ResourceKind::Binary};
    std::string media_type;
    SourceMetadata metadata{};
    bool operator==(const LockedResource &) const = default;
};

struct LockedEntry {
    std::string role;
    ModuleId module;
    std::string path;
    std::string symbol;
    bool operator==(const LockedEntry &) const = default;
};

struct ModuleContentLock {
    ContentDigest catalog;
    ContentDigest compiler;
    std::vector<std::string> capabilities;
    std::vector<LockedModule> modules;
    std::vector<LockedSource> sources;
    std::vector<LockedImport> imports;
    std::vector<LockedEntry> entries;
    std::vector<LockedResource> data{};
    bool operator==(const ModuleContentLock &) const = default;
    std::uint64_t RetainedBytes() const noexcept;
};

ModuleContentLock CreateModuleLock(const ResolvedModuleGraph &graph);
std::string EncodeModuleLock(const ModuleContentLock &lock);
ModuleContentLock DecodeModuleLock(std::string_view json);
void VerifyModuleLock(const ModuleContentLock &lock, const ResolvedModuleGraph &graph);
ContentDigest ModuleGraphDigest(const ResolvedModuleGraph &graph);
} // namespace prism::runtime
