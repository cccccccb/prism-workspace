#include "dsl_module_graph_p.hpp"
#include "dsl_module_lock_p.hpp"
#include <algorithm>
#include <tuple>

namespace prism::runtime {
using namespace module_detail;

namespace {
ContentDigest DefinitionDigest(const IndexedModule &definition, ContentDigest catalog)
{
    if (definition.native) {
        return catalog;
    }
    if (definition.manifest_source) {
        return definition.manifest_source->digest;
    }
    std::vector<std::string> dependencies;
    for (const auto &id : definition.dependencies) {
        dependencies.push_back(id.value);
    }
    std::sort(dependencies.begin(), dependencies.end());
    auto mounts = definition.resources;
    std::sort(mounts.begin(), mounts.end(),
              [](const auto &a, const auto &b) { return a.authority < b.authority; });
    return DigestContent(Json{
        {"id", definition.id.value},
        {"provider", definition.provider.value},
        {"root", definition.root},
        {"resources", mounts},
        {"requires",
         dependencies}}.dump());
}

LockedExport Export(const ResolvedModuleGraph &graph, const std::string &name,
                    const ModuleSymbol &symbol)
{
    LockedExport result{name, symbol.kind, {}, {}, {}};
    if (symbol.kind == ModuleSymbolKind::NativeType) {
        result.native_symbol = symbol.native_type.symbol.value;
    } else if (symbol.kind == ModuleSymbolKind::ValueType) {
        result.native_symbol = symbol.value_type.symbol.value;
    } else if (symbol.kind == ModuleSymbolKind::Extension) {
        result.native_symbol = symbol.extension.symbol.value;
    } else if (symbol.kind == ModuleSymbolKind::Geometry) {
        result.native_symbol = symbol.geometry.symbol.value;
    } else if (symbol.kind == ModuleSymbolKind::Domain) {
        result.native_symbol = symbol.domain.symbol.value;
    } else {
        const auto *unit = graph.Source(symbol.source);
        result.path = unit->source->path;
        result.symbol =
            Describe(unit->document.declarations[symbol.declaration.value - 1]).name.text;
    }
    return result;
}
} // namespace

ModuleContentLock CreateModuleLock(const ResolvedModuleGraph &graph)
{
    ModuleContentLock lock;
    lock.catalog = graph.Index()->CatalogDigest();
    lock.compiler = graph.Context().compiler_digest;
    lock.capabilities = graph.Context().capabilities;
    for (const auto &[id, module] : graph.Modules()) {
        const auto &definition = module.definition;
        LockedModule item;
        item.id = id;
        item.native = definition.native;
        item.provider = definition.provider;
        item.root = definition.root;
        item.resources = definition.resources;
        std::sort(item.resources.begin(), item.resources.end(),
                  [](const auto &a, const auto &b) { return a.authority < b.authority; });
        item.definition = DefinitionDigest(definition, lock.catalog);
        item.dependencies.assign(module.dependencies.begin(), module.dependencies.end());
        for (const auto &[name, symbol] : module.exports) {
            item.exports.push_back(Export(graph, name, symbol));
        }
        lock.modules.push_back(std::move(item));
    }
    for (const auto &unit : graph.Sources()) {
        lock.sources.push_back({unit.module, unit.source->provider, unit.source->path,
                                unit.source->uri, unit.source->digest, unit.source->metadata});
        const auto *scope = graph.Scope(unit.document.origin.id);
        for (const auto &[alias, target] : scope->imports) {
            lock.imports.push_back(
                {unit.module, unit.source->path, alias, target.module,
                 target.source.value ? graph.Source(target.source)->source->path : ""});
            lock.imports.back().kind =
                target.source.value ? SyntaxImportKind::Source : SyntaxImportKind::Module;
        }
        for (const auto &[alias, resource] : scope->resources) {
            const auto &ref = resource.value->reference;
            lock.imports.push_back({unit.module, unit.source->path, alias, ref.module, ref.path,
                                    SyntaxImportKind::Resource});
        }
    }
    for (const auto &resource : graph.DataResources()) {
        const auto &ref = resource->reference;
        lock.data.push_back({ref.module, ref.provider, ref.path, ref.content, ref.byte_size,
                             ref.kind, ref.media_type, resource->bytes->metadata});
    }
    std::sort(lock.data.begin(), lock.data.end(), [](const auto &a, const auto &b) {
        return std::tie(a.module, a.path) < std::tie(b.module, b.path);
    });
    std::sort(lock.sources.begin(), lock.sources.end(), [](const auto &a, const auto &b) {
        return std::tie(a.module, a.path) < std::tie(b.module, b.path);
    });
    std::sort(lock.imports.begin(), lock.imports.end(), [](const auto &a, const auto &b) {
        return std::tie(a.from_module, a.from_path, a.alias) <
               std::tie(b.from_module, b.from_path, b.alias);
    });
    for (const auto &entry : graph.Entries()) {
        const auto exported = Export(graph, entry.role, entry.symbol);
        lock.entries.push_back({entry.role, entry.symbol.module, exported.path, exported.symbol});
    }
    std::sort(lock.entries.begin(), lock.entries.end(),
              [](const auto &a, const auto &b) { return a.role < b.role; });
    FillImplementationDigests(lock);
    ValidateLock(lock);
    return lock;
}

void VerifyModuleLock(const ModuleContentLock &lock, const ResolvedModuleGraph &graph)
{
    ValidateLock(lock);
    if (lock != CreateModuleLock(graph)) {
        throw ModuleError(ModuleErrorCode::LockMismatch,
                          "Content lock does not match actual module sources/catalog/context");
    }
}

ContentDigest ModuleGraphDigest(const ResolvedModuleGraph &graph)
{
    return DigestContent(EncodeModuleLock(CreateModuleLock(graph)));
}

namespace module_detail {
class ImplementationDigests {
public:
    explicit ImplementationDigests(ModuleContentLock &lock) : lock_(lock)
    {
    }

    ContentDigest Visit(const ModuleId &id, std::size_t depth = 0)
    {
        Require(depth <= 128 && !active_.contains(id), "Content lock dependency cycle");
        if (done_.contains(id)) {
            return done_.at(id);
        }
        auto it = std::find_if(lock_.modules.begin(), lock_.modules.end(),
                               [&](const auto &item) { return item.id == id; });
        Require(it != lock_.modules.end(), "Missing lock module dependency");
        active_.insert(id);
        auto dependencies = Json::array();
        for (const auto &dependency : it->dependencies) {
            dependencies.push_back(
                Json{{"id", dependency.value},
                     {"implementation", DigestHex(Visit(dependency, depth + 1))}});
        }
        auto sources = Json::array();
        for (const auto &source : lock_.sources) {
            if (source.module == id) {
                sources.push_back(Json(source));
            }
        }
        auto imports = Json::array();
        auto data = Json::array();
        for (const auto &resource : lock_.data) {
            if (resource.module == id) {
                data.push_back(Json(resource));
            }
        }
        for (const auto &import : lock_.imports) {
            if (import.from_module == id) {
                imports.push_back(Json(import));
            }
        }
        it->implementation = DigestContent(Json{
            {"definition", DigestHex(it->definition)},
            {"provider", it->provider.value},
            {"root", it->root},
            {"exports", it->exports},
            {"resources", it->resources},
            {"sources", sources},
            {"imports", imports},
            {"data", data},
            {"dependencies", dependencies}}.dump());
        active_.erase(id);
        done_.emplace(id, it->implementation);
        return it->implementation;
    }

private:
    ModuleContentLock &lock_;
    std::set<ModuleId> active_;
    std::map<ModuleId, ContentDigest> done_;
};

void FillImplementationDigests(ModuleContentLock &lock)
{
    ImplementationDigests calculation(lock);
    for (const auto &module : lock.modules) {
        calculation.Visit(module.id);
    }
}
} // namespace module_detail
} // namespace prism::runtime
