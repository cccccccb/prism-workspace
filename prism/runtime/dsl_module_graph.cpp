#include "dsl_module_graph_p.hpp"
#include "dsl_module_json_p.hpp"
#include "prism/runtime/dsl_resource.hpp"
#include <algorithm>
#include <tuple>

namespace prism::runtime {
using namespace module_detail;

class ModuleGraphBuilder {
public:
    ModuleGraphBuilder(ModuleIndexLease index, ModuleBuildContext context, std::stop_token stop,
                       ModuleGraphLimits limits)
        : stop_(stop), limits_(limits)
    {
        Require(index != nullptr, "Missing frozen module index");
        Require(context.compiler_digest != ContentDigest{},
                "Compiler content identity is required");
        Require(context.capabilities.size() <= 128, "Too many target capabilities");
        std::sort(context.capabilities.begin(), context.capabilities.end());
        for (std::size_t i = 0; i < context.capabilities.size(); ++i) {
            Require(ModuleName(context.capabilities[i]) &&
                        (!i || context.capabilities[i] != context.capabilities[i - 1]),
                    "Invalid or duplicate target capability");
        }
        Require(limits.modules && limits.modules <= 128 && limits.files && limits.files <= 256 &&
                    limits.imports && limits.imports <= 2048 && limits.bytes &&
                    limits.bytes <= 8 * 1024 * 1024 && limits.depth <= 64 && limits.resources &&
                    limits.resources <= 256 && limits.resource_bytes &&
                    limits.resource_bytes <= 16 * 1024 * 1024 && limits.resource_entry_bytes &&
                    limits.resource_entry_bytes <= 16 * 1024 * 1024,
                "Invalid module graph limits");
        graph_.index_ = std::move(index);
        graph_.context_ = std::move(context);
    }

    ResolvedModuleLease Build(ApplicationModule application,
                              std::span<const ModuleEntryRequest> entries)
    {
        CheckSourceCancellation(stop_);
        Require(ModuleName(application.id.value) && application.id.value != "Prism" &&
                    !application.id.value.starts_with("Prism."),
                "Invalid application module name");
        if (graph_.index_->Find(application.id)) {
            throw ModuleError(ModuleErrorCode::Duplicate,
                              "Application module conflicts with index");
        }
        Require(!entries.empty() && entries.size() <= 32 && application.dependencies.size() <= 128,
                "Invalid entry/dependency count");
        graph_.index_->Provider(application.provider);
        graph_.resources_ = std::make_shared<const ResourceContext>(graph_.index_, application);
        IndexedModule root;
        root.id = application.id;
        root.provider = application.provider;
        root.root = NormalizeSourcePath(application.root, true);
        root.dependencies = application.dependencies;
        root.resources = application.resources;
        for (auto &mount : root.resources) {
            mount.source = NormalizeSourcePath(mount.source, true);
        }
        std::set<ModuleId> unique;
        for (const auto &id : root.dependencies) {
            Require(unique.insert(id).second && graph_.index_->Find(id),
                    "Invalid application dependency");
        }
        graph_.modules_.emplace(root.id, ResolvedModuleRecord{root, {}, {}});
        std::set<std::string> roles;
        for (const auto &entry : entries) {
            CheckSourceCancellation(stop_);
            Require(Identifier(entry.role) && roles.insert(entry.role).second,
                    "Invalid or duplicate entry role");
            auto path = entry.path;
            const auto fragment = path.find('#');
            std::string export_name;
            if (fragment != path.npos) {
                export_name = path.substr(fragment + 1);
                Require(Identifier(export_name), "Invalid entry export selector");
                path.resize(fragment);
            }
            const auto file = LoadFile(root.id, JoinPath(root.root, path), 0);
            const auto &document = graph_.Source(file)->document;
            if (export_name.empty()) {
                if (document.declarations.size() != 1 ||
                    !Describe(document.declarations.front()).implicit) {
                    throw ModuleError(ModuleErrorCode::InvalidEntry,
                                      "Explicit document entry requires #Export", document.origin,
                                      document.span);
                }
                export_name = "Default";
            }
            const auto symbol =
                PublicFileSymbol(graph_, file, {export_name, document.span}, document.origin);
            if (symbol.kind != ModuleSymbolKind::Document) {
                throw ModuleError(ModuleErrorCode::InvalidEntry, "Entry must export a document",
                                  document.origin, document.span);
            }
            graph_.entries_.push_back({entry.role, symbol});
        }
        VerifySources();
        return std::make_shared<const ResolvedModuleGraph>(std::move(graph_));
    }

private:
    using FileKey = std::tuple<ModuleId, SourceProviderId, std::string>;
    ResolvedModuleGraph graph_;
    std::stop_token stop_;
    ModuleGraphLimits limits_;
    std::map<FileKey, SourceId> files_;
    std::set<FileKey> active_files_;
    std::set<ModuleId> active_modules_;
    std::set<ModuleId> loaded_modules_;
    std::map<FileKey, ResourceLease> data_;
    std::vector<std::string> chain_;

    std::string Chain(std::string_view target) const
    {
        std::string text;
        for (const auto &item : chain_) {
            text += item + " -> ";
        }
        return text + std::string(target);
    }

    static ModuleErrorCode SourceFailure(SourceErrorCode code)
    {
        if (code == SourceErrorCode::Budget) {
            return ModuleErrorCode::Budget;
        }
        if (code == SourceErrorCode::Changed) {
            return ModuleErrorCode::SourceChanged;
        }
        return code == SourceErrorCode::Missing ? ModuleErrorCode::Missing
                                                : ModuleErrorCode::InvalidSource;
    }

    std::size_t bytes_{}, imports_{}, resource_bytes_{};

    void Depth(std::size_t depth)
    {
        CheckSourceCancellation(stop_);
        if (depth > limits_.depth) {
            throw ModuleError(ModuleErrorCode::Budget, "Module graph depth exceeded");
        }
    }

    void LoadModule(const ModuleId &id, std::size_t depth)
    {
        Depth(depth);
        if (active_modules_.contains(id)) {
            throw ModuleError(ModuleErrorCode::Cycle, "Import cycle: " + Chain(id.value));
        }
        if (loaded_modules_.contains(id)) {
            return;
        }
        const auto *definition = graph_.index_->Find(id);
        if (!definition) {
            throw ModuleError(ModuleErrorCode::Missing, "Unknown module: " + id.value);
        }
        if (!graph_.modules_.contains(id) && graph_.modules_.size() >= limits_.modules) {
            throw ModuleError(ModuleErrorCode::Budget, "Too many reachable modules");
        }
        active_modules_.insert(id);
        chain_.push_back(id.value);
        graph_.modules_.emplace(id, ResolvedModuleRecord{*definition, {}, {}});
        if (definition->native) {
            for (const auto &dependency : definition->dependencies) {
                LoadModule(dependency, depth + 1);
                graph_.modules_.at(id).dependencies.insert(dependency);
            }
            for (const auto &type : graph_.index_->Catalog()->Types()) {
                if (type.key.module == id) {
                    graph_.modules_.at(id).exports.emplace(
                        type.name,
                        ModuleSymbol{
                            ModuleSymbolKind::NativeType, id, {}, {}, type.key, {}, {}, {}});
                }
            }
            for (const auto &type : graph_.index_->Catalog()->ValueTypes()) {
                if (type.key.module != id) {
                    continue;
                }
                ModuleSymbol symbol;
                symbol.kind = ModuleSymbolKind::ValueType;
                symbol.module = id;
                symbol.value_type = type.key;
                graph_.modules_.at(id).exports.emplace(type.name, symbol);
            }
            for (const auto &extension : graph_.index_->Catalog()->Extensions()) {
                if (extension.key.module != id) {
                    continue;
                }
                ModuleSymbol symbol;
                symbol.kind = ModuleSymbolKind::Extension;
                symbol.module = id;
                symbol.extension = extension.key;
                graph_.modules_.at(id).exports.emplace(extension.name, symbol);
            }
            for (const auto &geometry : graph_.index_->Catalog()->Geometries()) {
                if (geometry.key.module != id) {
                    continue;
                }
                ModuleSymbol symbol;
                symbol.kind = ModuleSymbolKind::Geometry;
                symbol.module = id;
                symbol.geometry = geometry.key;
                graph_.modules_.at(id).exports.emplace(geometry.name, symbol);
            }
            for (const auto &domain : graph_.index_->Catalog()->Domains()) {
                if (domain.key.module != id) {
                    continue;
                }
                ModuleSymbol symbol;
                symbol.kind = ModuleSymbolKind::Domain;
                symbol.module = id;
                symbol.domain = domain.key;
                graph_.modules_.at(id).exports.emplace(domain.name, symbol);
            }
        } else {
            for (const auto &item : definition->exports) {
                const auto file = LoadFile(id, JoinPath(definition->root, item.source), depth + 1);
                const auto &document = graph_.Source(file)->document;
                const auto symbol =
                    PublicFileSymbol(graph_, file, {item.symbol, document.span}, document.origin);
                if (symbol.kind != item.kind) {
                    throw ModuleError(ModuleErrorCode::InvalidManifest,
                                      "Export kind differs from declaration", document.origin,
                                      document.span);
                }
                graph_.modules_.at(id).exports.emplace(item.name, symbol);
            }
        }
        active_modules_.erase(id);
        loaded_modules_.insert(id);
        chain_.pop_back();
    }

    SourceId LoadFile(const ModuleId &module, const std::string &path, std::size_t depth)
    {
        Depth(depth);
        const auto definition = graph_.modules_.at(module).definition;
        const FileKey key{module, definition.provider, path};
        if (active_files_.contains(key)) {
            throw ModuleError(ModuleErrorCode::Cycle,
                              "File import cycle: " + Chain(module.value + ":" + path));
        }
        const auto found = files_.find(key);
        if (found != files_.end()) {
            return found->second;
        }
        if (graph_.sources_.size() >= limits_.files) {
            throw ModuleError(ModuleErrorCode::Budget, "Too many source files");
        }
        auto source = graph_.index_->Provider(definition.provider)->Read(path, stop_);
        if (source->bytes.size() > limits_.bytes - bytes_) {
            throw ModuleError(ModuleErrorCode::Budget, "Module source byte budget exceeded");
        }
        bytes_ += source->bytes.size();
        const SourceId id{static_cast<std::uint32_t>(graph_.sources_.size() + 1)};
        auto document = ParseDocument(source->bytes, {id, source->uri});
        graph_.sources_.push_back({module, std::move(source), std::move(document)});
        graph_.scopes_.emplace_back();
        files_.emplace(key, id);
        active_files_.insert(key);
        chain_.push_back(module.value + ":" + path);
        BuildScope(id);
        // Copy import list: recursive loads can relocate the source vector.
        const auto declarations = graph_.Source(id)->document.imports;
        for (const auto &import : declarations) {
            try {
                LoadImport(id, import, depth + 1);
            } catch (const ModuleError &error) {
                if (error.Span().source.value) {
                    throw;
                }
                throw ModuleError(error.Code(), error.Message(), graph_.Source(id)->document.origin,
                                  import.target.span);
            } catch (const SourceError &error) {
                if (error.Code() == SourceErrorCode::Cancelled) {
                    throw;
                }
                throw ModuleError(SourceFailure(error.Code()), error.what(),
                                  graph_.Source(id)->document.origin, import.target.span);
            }
        }
        active_files_.erase(key);
        chain_.pop_back();
        return id;
    }

    void BuildScope(SourceId id)
    {
        const auto &unit = *graph_.Source(id);
        auto &scope = graph_.scopes_[id.value - 1];
        for (std::size_t i = 0; i < unit.document.declarations.size(); ++i) {
            const auto info = Describe(unit.document.declarations[i]);
            scope.declarations.emplace(
                info.name.text, ModuleSymbol{info.kind,
                                             unit.module,
                                             id,
                                             DeclarationId{static_cast<std::uint32_t>(i + 1)},
                                             {},
                                             {},
                                             {},
                                             {}});
        }
        for (const auto &import : unit.document.imports) {
            if (scope.declarations.contains(import.alias.text)) {
                throw ModuleError(ModuleErrorCode::Shadowing, "Import shadows file declaration",
                                  unit.document.origin, import.alias.span);
            }
            if (import.kind == SyntaxImportKind::Resource) {
                scope.resources.emplace(import.alias.text, ImportedResource{});
            } else {
                scope.imports.emplace(import.alias.text, ModuleNamespace{});
            }
        }
        for (const auto &declaration : unit.document.declarations) {
            const auto *component = std::get_if<SyntaxComponent>(&declaration);
            const auto *document = std::get_if<SyntaxDocumentExport>(&declaration);
            if (!component && !document) {
                continue;
            }
            const auto &parameters = component ? component->parameters : document->models;
            for (const auto &parameter : parameters) {
                if (scope.declarations.contains(parameter.name.text) ||
                    scope.imports.contains(parameter.name.text) ||
                    scope.resources.contains(parameter.name.text)) {
                    throw ModuleError(ModuleErrorCode::Shadowing, "Parameter shadows file symbol",
                                      unit.document.origin, parameter.name.span);
                }
            }
        }
    }

    void LoadImport(SourceId from, const SyntaxImport &import, std::size_t depth)
    {
        Depth(depth);
        if (++imports_ > limits_.imports) {
            throw ModuleError(ModuleErrorCode::Budget, "Too many import edges");
        }
        const auto unit = graph_.Source(from);
        const auto module = unit->module;
        const auto definition = graph_.modules_.at(module).definition;
        ModuleNamespace target;
        if (import.kind == SyntaxImportKind::Module) {
            target.module = ModuleId{import.target.text};
            if (std::find(definition.dependencies.begin(), definition.dependencies.end(),
                          target.module) == definition.dependencies.end()) {
                throw ModuleError(ModuleErrorCode::UndeclaredDependency,
                                  "Module not in declared dependencies: " + target.module.value);
            }
            LoadModule(target.module, depth + 1);
            graph_.modules_.at(module).dependencies.insert(target.module);
        } else if (import.kind == SyntaxImportKind::Source) {
            const auto location =
                graph_.resources_->Resolve(module, unit->source->path, import.target.text);
            target.module = location.module;
            if (target.module != module) {
                LoadModule(target.module, depth + 1);
                graph_.modules_.at(module).dependencies.insert(target.module);
            }
            target.source = LoadFile(target.module, location.path, depth + 1);
        } else {
            LoadData(from, import, depth);
            return;
        }
        graph_.scopes_[from.value - 1].imports.at(import.alias.text) = std::move(target);
    }

    void LoadData(SourceId from, const SyntaxImport &import, std::size_t depth)
    {
        Depth(depth);
        const auto &unit = *graph_.Source(from);
        const auto location =
            graph_.resources_->Resolve(unit.module, unit.source->path, import.target.text);
        if (!graph_.modules_.contains(location.module)) {
            if (graph_.modules_.size() >= limits_.modules) {
                throw ModuleError(ModuleErrorCode::Budget, "Too many resource modules");
            }
            // Data imports capture metadata only, without loading a module's UI exports.
            const auto &definition = *graph_.index_->Find(location.module);
            graph_.modules_.emplace(location.module, ResolvedModuleRecord{definition, {}, {}});
        }
        if (location.module != unit.module) {
            graph_.modules_.at(unit.module).dependencies.insert(location.module);
        }
        const FileKey key{location.module, location.provider->Id(), location.path};
        auto found = data_.find(key);
        if (found == data_.end()) {
            if (data_.size() >= limits_.resources) {
                throw ModuleError(ModuleErrorCode::Budget, "Too many data resources");
            }
            const auto remaining = limits_.resource_bytes - resource_bytes_;
            auto resource = graph_.resources_->Read(
                unit.module, unit.source->path, import.target.text,
                std::max<std::size_t>(1, std::min(remaining, limits_.resource_entry_bytes)), stop_);
            if (resource->reference.byte_size > remaining) {
                throw ModuleError(ModuleErrorCode::Budget, "Data resource byte budget exceeded");
            }
            resource_bytes_ += resource->reference.byte_size;
            graph_.data_.push_back(resource);
            found = data_.emplace(key, std::move(resource)).first;
        }
        graph_.scopes_[from.value - 1].resources.at(import.alias.text) =
            ImportedResource{found->second, import.target.span};
    }

    void VerifySources()
    {
        for (const auto &resource : graph_.data_) {
            graph_.resources_->Verify(resource, stop_);
        }
        for (const auto &unit : graph_.sources_) {
            const auto current =
                graph_.index_->Provider(unit.source->provider)->Read(unit.source->path, stop_);
            if (current->digest != unit.source->digest ||
                current->metadata != unit.source->metadata) {
                throw SourceError(SourceErrorCode::Changed,
                                  "Source changed during module resolution: " + unit.source->path);
            }
        }
        for (const auto &[id, module] : graph_.modules_) {
            if (const auto &manifest = module.definition.manifest_source) {
                const auto current =
                    graph_.index_->Provider(manifest->provider)->Read(manifest->path, stop_);
                if (current->digest != manifest->digest) {
                    throw SourceError(SourceErrorCode::Changed,
                                      "Module manifest changed since index freeze");
                }
            }
        }
    }
};

ResolvedModuleLease ResolveModules(ModuleIndexLease index, ApplicationModule application,
                                   std::span<const ModuleEntryRequest> entries,
                                   ModuleBuildContext context, std::stop_token stop,
                                   ModuleGraphLimits limits)
{
    return ModuleGraphBuilder(std::move(index), std::move(context), stop, limits)
        .Build(std::move(application), entries);
}
} // namespace prism::runtime
