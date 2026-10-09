#pragma once

#include "prism/compiler/error.hpp"
#include "prism/runtime/dsl_catalog.hpp"
#include "prism/runtime/dsl_source.hpp"
#include "prism/runtime/dsl_syntax.hpp"
#include <map>
#include <set>
#include <span>

namespace prism::runtime {

enum class ModuleErrorCode {
    InvalidManifest,
    Duplicate,
    Missing,
    UndeclaredDependency,
    Cycle,
    Budget,
    UnsupportedSource,
    UnknownSymbol,
    NotExported,
    Shadowing,
    InvalidEntry,
    LockMismatch,
    InvalidSource,
    SourceChanged,
    InvalidSemantic
};

class ModuleError : public compiler::CompilerError {
public:
    ModuleError(ModuleErrorCode code, std::string message, SourceOrigin origin = {},
                SourceSpan span = {});
    ModuleErrorCode Code() const noexcept;

private:
    ModuleErrorCode code_;
};

enum class ModuleSymbolKind {
    NativeType,
    Component,
    Constant,
    Document,
    Parameter,
    Namespace,
    ValueType,
    EnumMember,
    Extension,
    Geometry,
    Domain
};

struct ModuleRequirement {
    ModuleId module;
};

struct ModuleExport {
    std::string name;
    ModuleSymbolKind kind{ModuleSymbolKind::Component};
    std::string source;
    std::string symbol;
};

struct ModuleResourceMount {
    std::string authority;
    std::string source;
    bool operator==(const ModuleResourceMount &) const = default;
};

struct ModuleManifest {
    ModuleId id;
    std::vector<ModuleRequirement> requires_modules;
    std::vector<ModuleExport> exports;
    std::vector<ModuleResourceMount> resources;
};

ModuleManifest ParseModuleManifest(std::string_view json);

struct IndexedModule {
    ModuleId id;
    std::vector<ModuleId> dependencies;
    SourceProviderId provider;
    std::string root;
    SourceLease manifest_source;
    std::vector<ModuleExport> exports;
    std::vector<ModuleResourceMount> resources;
    bool native{};
};
class ModuleIndexBuilder;

class ModuleIndex {
public:
    const IndexedModule *Find(const ModuleId &id) const;
    std::shared_ptr<const SourceProvider> Provider(const SourceProviderId &id) const;
    CatalogLease Catalog() const;
    ContentDigest CatalogDigest() const;

private:
    CatalogLease catalog_;
    ContentDigest catalog_digest_;
    std::map<SourceProviderId, std::shared_ptr<const SourceProvider>> providers_;
    std::map<ModuleId, IndexedModule> modules_;
    friend class ModuleIndexBuilder;
};

using ModuleIndexLease = std::shared_ptr<const ModuleIndex>;

class ModuleIndexBuilder {
public:
    explicit ModuleIndexBuilder(CatalogLease catalog);
    void AddProvider(std::shared_ptr<const SourceProvider> provider);
    void AddSourceModule(const SourceProviderId &provider, std::string_view manifest_path,
                         std::stop_token stop = {});
    ModuleIndexLease Freeze() const;

private:
    ModuleIndex index_;
};

ContentDigest CatalogContentDigest(const FrozenCatalog &catalog);

// Application roots are explicit trusted context, not inferred from cwd or imports.
struct ApplicationModule {
    ModuleId id;
    SourceProviderId provider;
    std::string root;
    std::vector<ModuleId> dependencies;
};

struct ModuleEntryRequest {
    std::string role;
    std::string path; // Relative to application root, optionally file.prism#Export.
};

struct ModuleBuildContext {
    ContentDigest compiler_digest;
    std::vector<std::string> capabilities;
};

struct ModuleGraphLimits {
    std::size_t modules{128};
    std::size_t files{256};
    std::size_t imports{2048};
    std::size_t bytes{8 * 1024 * 1024};
    std::size_t depth{64};
};
using DeclarationId = CatalogId<struct DslDeclarationTag>;

struct ModuleSymbol {
    ModuleSymbolKind kind{ModuleSymbolKind::Document};
    ModuleId module;
    SourceId source{};
    DeclarationId declaration{};
    TypeKey native_type;
    std::optional<std::size_t> parameter;
    ValueTypeKey value_type;
    std::optional<std::size_t> enum_member;
    ExtensionKey extension{};
    GeometryKey geometry{};
    DomainKey domain{};
};

struct ModuleSourceUnit {
    ModuleId module;
    SourceLease source;
    SyntaxDocument document;
};

struct ResolvedModuleEntry {
    std::string role;
    ModuleSymbol symbol;
};

struct ModuleNamespace {
    ModuleId module;
    SourceId source{}; // Zero refers to the module's manifest export namespace.
};

struct ModuleFileScope {
    std::map<std::string, ModuleSymbol, std::less<>> declarations;
    std::map<std::string, ModuleNamespace, std::less<>> imports;
};

struct ResolvedModuleRecord {
    IndexedModule definition;
    std::map<std::string, ModuleSymbol, std::less<>> exports;
    std::set<ModuleId> dependencies; // Actual reachable edges, not the allowed dependency list.
};
class ModuleGraphBuilder;

class ResolvedModuleGraph {
public:
    std::span<const ModuleSourceUnit> Sources() const;
    std::span<const ResolvedModuleEntry> Entries() const;
    const ModuleSourceUnit *Source(SourceId id) const;
    const ModuleFileScope *Scope(SourceId id) const;
    const std::map<ModuleId, ResolvedModuleRecord> &Modules() const;
    ModuleSymbol Resolve(SourceId source, const SyntaxName &name, DeclarationId owner = {}) const;
    const ModuleBuildContext &Context() const;
    ExtensionKey ResolveExtension(SourceId, const SyntaxName &) const;
    ModuleIndexLease Index() const;

private:
    ModuleIndexLease index_;
    ModuleBuildContext context_;
    std::vector<ModuleSourceUnit> sources_;
    std::vector<ModuleFileScope> scopes_;
    std::vector<ResolvedModuleEntry> entries_;
    std::map<ModuleId, ResolvedModuleRecord> modules_;
    friend class ModuleGraphBuilder;
};

using ResolvedModuleLease = std::shared_ptr<const ResolvedModuleGraph>;
ResolvedModuleLease ResolveModules(ModuleIndexLease index, ApplicationModule application,
                                   std::span<const ModuleEntryRequest> entries,
                                   ModuleBuildContext context, std::stop_token stop = {},
                                   ModuleGraphLimits limits = {});
} // namespace prism::runtime
