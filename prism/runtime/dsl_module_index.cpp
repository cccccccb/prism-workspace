#include "dsl_module_json_p.hpp"
#include "prism/runtime/dsl_module.hpp"
#include <algorithm>

namespace prism::runtime {
const IndexedModule *ModuleIndex::Find(const ModuleId &id) const
{
    const auto it = modules_.find(id);
    return it == modules_.end() ? nullptr : &it->second;
}

const IndexedModule *ModuleIndex::ResourceOwner(std::string_view authority) const
{
    for (const auto &[id, module] : modules_) {
        for (const auto &mount : module.resources) {
            if (mount.authority == authority) {
                return &module;
            }
        }
    }
    return nullptr;
}

std::shared_ptr<const SourceProvider> ModuleIndex::Provider(const SourceProviderId &id) const
{
    const auto it = providers_.find(id);
    if (it == providers_.end()) {
        throw ModuleError(ModuleErrorCode::Missing, "Unknown source provider: " + id.value);
    }
    return it->second;
}

CatalogLease ModuleIndex::Catalog() const
{
    return catalog_;
}

ContentDigest ModuleIndex::CatalogDigest() const
{
    return catalog_digest_;
}

ModuleIndexBuilder::ModuleIndexBuilder(CatalogLease catalog)
{
    module_detail::Require(catalog != nullptr, "Missing SDK catalog");
    index_.catalog_ = std::move(catalog);
    index_.catalog_digest_ = CatalogContentDigest(*index_.catalog_);
    module_detail::Require(index_.catalog_->Modules().size() <= 128, "Too many SDK modules");
    for (const auto &item : index_.catalog_->Modules()) {
        IndexedModule module;
        module.id = item.id;
        module.dependencies = item.dependencies;
        module.native = true;
        index_.modules_.emplace(item.id, std::move(module));
    }
}

void ModuleIndexBuilder::AddProvider(std::shared_ptr<const SourceProvider> provider)
{
    module_detail::Require(provider != nullptr && index_.providers_.size() < 128,
                           "Invalid provider registration");
    if (!index_.providers_.emplace(provider->Id(), provider).second) {
        throw ModuleError(ModuleErrorCode::Duplicate,
                          "Duplicate provider instance: " + provider->Id().value);
    }
}

void ModuleIndexBuilder::AddSourceModule(const SourceProviderId &provider, std::string_view path,
                                         std::stop_token stop)
{
    auto source = index_.Provider(provider)->Read(path, stop);
    ModuleManifest manifest;
    try {
        manifest = ParseModuleManifest(source->bytes);
    } catch (const ModuleError &error) {
        throw ModuleError(error.Code(), error.Message(), {SourceId{0}, source->uri});
    } catch (const SourceError &error) {
        throw ModuleError(ModuleErrorCode::InvalidSource, error.what(), {SourceId{0}, source->uri});
    }
    if (manifest.id.value == "Prism" || manifest.id.value.starts_with("Prism.")) {
        throw ModuleError(ModuleErrorCode::Duplicate, "Application cannot replace SDK namespace");
    }
    IndexedModule module;
    module.id = manifest.id;
    module.provider = provider;
    module.root = module_detail::ParentPath(source->path);
    module.manifest_source = std::move(source);
    module.exports = std::move(manifest.exports);
    module.resources = std::move(manifest.resources);
    for (const auto &item : manifest.requires_modules) {
        module.dependencies.push_back(item.module);
    }
    if (index_.modules_.size() >= 128) {
        throw ModuleError(ModuleErrorCode::Budget, "Module index exceeds 128 modules");
    }
    if (!index_.modules_.emplace(module.id, module).second) {
        throw ModuleError(ModuleErrorCode::Duplicate,
                          "Multiple implementations of module: " + module.id.value);
    }
}

namespace {
class IndexValidator {
public:
    explicit IndexValidator(const ModuleIndex &index) : index_(index)
    {
    }

    void Visit(const IndexedModule &module, std::size_t depth = 0)
    {
        if (depth > 128 || visiting_.contains(module.id)) {
            throw ModuleError(ModuleErrorCode::Cycle,
                              "Module dependency cycle: " + Chain(module.id));
        }
        if (done_.contains(module.id)) {
            return;
        }
        visiting_.insert(module.id);
        chain_.push_back(module.id.value);
        for (const auto &dependency : module.dependencies) {
            const auto *target = index_.Find(dependency);
            if (!target) {
                throw ModuleError(ModuleErrorCode::Missing,
                                  "Missing required module: " + dependency.value);
            }
            Visit(*target, depth + 1);
        }
        visiting_.erase(module.id);
        chain_.pop_back();
        done_.insert(module.id);
    }

private:
    const ModuleIndex &index_;
    std::set<ModuleId> visiting_, done_;
    std::vector<std::string> chain_;

    std::string Chain(const ModuleId &target) const
    {
        std::string text;
        for (const auto &item : chain_) {
            text += item + " -> ";
        }
        return text + target.value;
    }
};
} // namespace

ModuleIndexLease ModuleIndexBuilder::Freeze() const
{
    IndexValidator validator(index_);
    std::set<std::string> authorities;
    for (const auto &[id, module] : index_.modules_) {
        module_detail::Require(module_detail::ModuleName(id.value), "Invalid SDK module name");
        for (const auto &mount : module.resources) {
            if (!authorities.insert(mount.authority).second) {
                throw ModuleError(ModuleErrorCode::Duplicate,
                                  "Duplicate resource authority: " + mount.authority);
            }
        }
        validator.Visit(module);
    }
    return std::make_shared<const ModuleIndex>(index_);
}
} // namespace prism::runtime
