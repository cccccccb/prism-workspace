#include "dsl_module_lock_p.hpp"
#include <algorithm>
#include <tuple>

namespace prism::runtime::module_detail {
namespace {
bool Canonical(std::string_view path, bool root = false)
{
    return path == NormalizeSourcePath(path, root);
}

void Identity(std::string_view value, std::size_t limit = 128)
{
    Require(!value.empty() && value.size() <= limit && ValidSourceUtf8(value),
            "Invalid source identity in lock");
}
} // namespace

void ValidateLock(const ModuleContentLock &lock)
{
    Require(lock.catalog != ContentDigest{} && lock.compiler != ContentDigest{},
            "Missing catalog/compiler digest");
    Require(!lock.modules.empty() && lock.modules.size() <= 128 && lock.sources.size() <= 256 &&
                lock.imports.size() <= 2048 && !lock.entries.empty() && lock.entries.size() <= 32 &&
                lock.capabilities.size() <= 128 && lock.data.size() <= 256,
            "Invalid lock collection budget");
    std::string previous_capability;
    for (const auto &capability : lock.capabilities) {
        Require(ModuleName(capability) && capability > previous_capability,
                "Noncanonical target capabilities");
        previous_capability = capability;
    }
    std::map<ModuleId, const LockedModule *> modules;
    ModuleId previous_module;
    std::set<std::string> authorities;
    for (const auto &module : lock.modules) {
        Require(ModuleName(module.id.value) && module.id > previous_module,
                "Duplicate/noncanonical lock module");
        Require(Canonical(module.root, true), "Noncanonical module root");
        Require(module.definition != ContentDigest{} && module.implementation != ContentDigest{},
                "Missing module digest");
        if (module.native) {
            Require(module.provider.value.empty() && module.root.empty() &&
                        module.resources.empty(),
                    "Native module has a source provider");
        } else {
            Identity(module.provider.value);
        }
        Require(module.dependencies.size() <= 128 && module.exports.size() <= 8192,
                "Module lock budget exceeded");
        Require(module.resources.size() <= 1024, "Resource metadata budget exceeded");
        std::string previous_authority;
        for (const auto &mount : module.resources) {
            Require(ModuleName(mount.authority) && mount.authority > previous_authority &&
                        authorities.insert(mount.authority).second && Canonical(mount.source, true),
                    "Invalid/duplicate resource authority metadata");
            previous_authority = mount.authority;
        }
        modules.emplace(module.id, &module);
        previous_module = module.id;
    }
    using FileKey = std::pair<ModuleId, std::string>;
    std::map<FileKey, const LockedSource *> sources;
    FileKey previous_source;
    for (const auto &source : lock.sources) {
        const FileKey key{source.module, source.path};
        Require(key > previous_source && modules.contains(source.module),
                "Duplicate/noncanonical/missing source module");
        const auto &module = *modules.at(source.module);
        Require(!module.native && source.provider == module.provider && Canonical(source.path) &&
                    (module.root.empty() || source.path.starts_with(module.root + '/')),
                "Invalid lock source provenance");
        Identity(source.uri, 8193);
        Require(source.content != ContentDigest{}, "Missing source digest");
        Require(ValidSourceMetadata(source.metadata) &&
                    (!source.metadata.kind || source.metadata.kind == SourceEntryKind::Text),
                "Invalid source declaration in lock");
        sources.emplace(key, &source);
        previous_source = key;
    }
    for (const auto &module : lock.modules) {
        ModuleId previous_dependency;
        for (const auto &dependency : module.dependencies) {
            Require(dependency > previous_dependency && modules.contains(dependency),
                    "Invalid/noncanonical lock dependency");
            previous_dependency = dependency;
        }
        std::string previous_export;
        for (const auto &item : module.exports) {
            Require(Identifier(item.name) && item.name > previous_export,
                    "Invalid/duplicate/noncanonical lock export");
            if (module.native) {
                Require((item.kind == ModuleSymbolKind::NativeType ||
                         item.kind == ModuleSymbolKind::ValueType ||
                         item.kind == ModuleSymbolKind::Extension ||
                         item.kind == ModuleSymbolKind::Geometry ||
                         item.kind == ModuleSymbolKind::Domain) &&
                            item.native_symbol && item.path.empty() && item.symbol.empty(),
                        "Invalid native export");
            } else {
                Require(item.kind >= ModuleSymbolKind::Component &&
                            item.kind <= ModuleSymbolKind::Document && !item.native_symbol &&
                            Identifier(item.symbol) && sources.contains({module.id, item.path}),
                        "Invalid source export");
            }
            previous_export = item.name;
        }
    }
    std::set<FileKey> data;
    FileKey previous_data;
    std::uint64_t data_bytes{};
    for (const auto &resource : lock.data) {
        const FileKey key{resource.module, resource.path};
        Require(key > previous_data && modules.contains(resource.module),
                "Invalid resource ordering/module");
        const auto &module = *modules.at(resource.module);
        Require(!module.native && module.provider == resource.provider &&
                    Canonical(resource.path) &&
                    (module.root.empty() || resource.path.starts_with(module.root + '/')) &&
                    resource.content != ContentDigest{} && resource.kind == ResourceKind::Binary &&
                    resource.media_type == "application/octet-stream" &&
                    ValidSourceMetadata(resource.metadata) &&
                    resource.byte_size <= 16 * 1024 * 1024 - data_bytes,
                "Invalid data resource provenance/identity/budget");
        data_bytes += resource.byte_size;
        data.insert(key);
        previous_data = key;
    }
    std::tuple<ModuleId, std::string, std::string> previous_import;
    for (const auto &import : lock.imports) {
        const auto key = std::make_tuple(import.from_module, import.from_path, import.alias);
        Require(key > previous_import && Identifier(import.alias) &&
                    sources.contains({import.from_module, import.from_path}) &&
                    modules.contains(import.to_module),
                "Invalid/duplicate/noncanonical import");
        if (import.kind == SyntaxImportKind::Module) {
            const auto &dependencies = modules.at(import.from_module)->dependencies;
            Require(import.to_path.empty() && std::find(dependencies.begin(), dependencies.end(),
                                                        import.to_module) != dependencies.end(),
                    "Import dependency missing");
        } else {
            const auto &dependencies = modules.at(import.from_module)->dependencies;
            Require((import.kind == SyntaxImportKind::Source ||
                     import.kind == SyntaxImportKind::Resource) &&
                        (import.kind == SyntaxImportKind::Source
                             ? sources.contains({import.to_module, import.to_path})
                             : data.contains({import.to_module, import.to_path})) &&
                        (import.to_module == import.from_module ||
                         std::find(dependencies.begin(), dependencies.end(), import.to_module) !=
                             dependencies.end()),
                    "File import lacks source or declared dependency");
        }
        previous_import = key;
    }
    std::string previous_entry;
    for (const auto &entry : lock.entries) {
        Require(Identifier(entry.role) && entry.role > previous_entry && Identifier(entry.symbol) &&
                    sources.contains({entry.module, entry.path}),
                "Invalid/duplicate/noncanonical entry");
        previous_entry = entry.role;
    }
    auto computed = lock;
    FillImplementationDigests(computed);
    Require(computed == lock, "Module implementation digest mismatch");
}
} // namespace prism::runtime::module_detail
