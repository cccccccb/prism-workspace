#include "prism/runtime/dsl_resource.hpp"
#include "dsl_module_json_p.hpp"
#include <algorithm>

namespace prism::runtime {
namespace {
bool WithinRoot(std::string_view path, std::string_view root)
{
    return root.empty() ||
           (path.starts_with(root) && path.size() > root.size() && path[root.size()] == '/');
}

const ModuleResourceMount *FindMount(const IndexedModule &module, std::string_view authority)
{
    const auto it =
        std::find_if(module.resources.begin(), module.resources.end(),
                     [authority](const auto &mount) { return mount.authority == authority; });
    return it == module.resources.end() ? nullptr : &*it;
}
} // namespace

ResourceContext::ResourceContext(ModuleIndexLease index, ApplicationModule application)
    : index_(std::move(index))
{
    using module_detail::Require;
    Require(index_ && module_detail::ModuleName(application.id.value) &&
                application.id.value != "Prism" && !application.id.value.starts_with("Prism."),
            "Invalid application resource context");
    if (index_->Find(application.id)) {
        throw ModuleError(ModuleErrorCode::Duplicate, "Application conflicts with module index");
    }
    index_->Provider(application.provider);
    Require(application.dependencies.size() <= 128 && application.resources.size() <= 1024,
            "Application resource context budget exceeded");
    std::set<ModuleId> dependencies;
    for (const auto &id : application.dependencies) {
        Require(index_->Find(id) && dependencies.insert(id).second,
                "Invalid application dependency");
    }
    std::set<std::string> authorities;
    for (auto &mount : application.resources) {
        Require(module_detail::ModuleName(mount.authority), "Invalid resource authority");
        mount.source = NormalizeSourcePath(mount.source, true);
        if (!authorities.insert(mount.authority).second || index_->ResourceOwner(mount.authority)) {
            throw ModuleError(ModuleErrorCode::Duplicate,
                              "Duplicate resource authority: " + mount.authority);
        }
    }

    application_.id = std::move(application.id);
    application_.provider = std::move(application.provider);
    application_.root = NormalizeSourcePath(application.root, true);
    application_.dependencies = std::move(application.dependencies);
    application_.resources = std::move(application.resources);
}

const IndexedModule &ResourceContext::Module(const ModuleId &id) const
{
    if (id == application_.id) {
        return application_;
    }
    if (const auto *module = index_->Find(id)) {
        return *module;
    }
    throw ModuleError(ModuleErrorCode::Missing, "Unknown resource module: " + id.value);
}

const IndexedModule &ResourceContext::Authority(std::string_view authority) const
{
    if (FindMount(application_, authority)) {
        return application_;
    }
    if (const auto *owner = index_->ResourceOwner(authority)) {
        return *owner;
    }
    throw ModuleError(ModuleErrorCode::Missing,
                      "Unknown resource authority: " + std::string(authority));
}

ResourceLocation ResourceContext::Resolve(const ModuleId &from, std::string_view source_path,
                                          std::string_view uri) const
{
    const auto &owner = Module(from);
    const auto source = NormalizeSourcePath(source_path);
    if (owner.native || !WithinRoot(source, owner.root)) {
        throw SourceError(SourceErrorCode::InvalidPath,
                          "Source does not belong to resource module");
    }
    if (!uri.starts_with("res://")) {
        const auto path = module_detail::JoinPath(module_detail::ParentPath(source), uri);
        return {owner.id, index_->Provider(owner.provider), NormalizeSourcePath(path)};
    }

    const auto tail = uri.substr(6);
    const auto slash = tail.find('/');
    const auto authority = tail.substr(0, slash);
    if (!module_detail::ModuleName(authority)) {
        throw SourceError(SourceErrorCode::InvalidPath, "Invalid resource authority");
    }
    const auto &target = Authority(authority);
    if (target.id != owner.id && std::find(owner.dependencies.begin(), owner.dependencies.end(),
                                           target.id) == owner.dependencies.end()) {
        throw ModuleError(ModuleErrorCode::UndeclaredDependency,
                          "Resource module not in declared dependencies: " + target.id.value);
    }
    const auto *mount = FindMount(target, authority);
    const auto root =
        mount->source.empty() ? target.root : module_detail::JoinPath(target.root, mount->source);
    const auto provider = index_->Provider(target.provider);
    if (slash == tail.npos) {
        const auto entry = provider->DirectoryEntry(root);
        if (!entry) {
            throw SourceError(SourceErrorCode::Missing, "No explicit resource directory entry");
        }
        const auto path = NormalizeSourcePath(*entry);
        if (!WithinRoot(path, root) || !WithinRoot(path, target.root)) {
            throw SourceError(SourceErrorCode::InvalidPath,
                              "Directory entry escapes resource mount");
        }
        return {target.id, provider, path};
    }
    const auto relative = NormalizeSourcePath(tail.substr(slash + 1));
    return {target.id, index_->Provider(target.provider),
            NormalizeSourcePath(module_detail::JoinPath(root, relative))};
}

void ResourceContext::VerifyManifest(const IndexedModule &module, std::stop_token stop) const
{
    if (const auto &manifest = module.manifest_source) {
        const auto current = index_->Provider(manifest->provider)->Read(manifest->path, stop);
        if (current->digest != manifest->digest) {
            throw SourceError(SourceErrorCode::Changed, "Resource mount manifest changed");
        }
    }
}

ResourceLease ResourceContext::Read(const ModuleId &from, std::string_view source_path,
                                    std::string_view uri, std::size_t byte_limit,
                                    std::stop_token stop) const
{
    CheckSourceCancellation(stop);
    const auto location = Resolve(from, source_path, uri);
    VerifyManifest(Module(from), stop);
    VerifyManifest(Module(location.module), stop);

    auto bytes = location.provider->ReadBinary(location.path, byte_limit, stop);
    ResourceRef reference{location.module, bytes->provider, bytes->provider_instance,
                          bytes->path,     bytes->digest,   bytes->bytes.size()};
    reference.container = bytes->metadata.container;
    VerifyManifest(Module(from), stop);
    VerifyManifest(Module(location.module), stop);
    CheckSourceCancellation(stop);
    return std::make_shared<const ResolvedResource>(
        ResolvedResource{std::move(reference), std::move(bytes)});
}

void ResourceContext::Verify(const ResourceLease &resource, std::stop_token stop) const
{
    CheckSourceCancellation(stop);
    if (!resource || !resource->bytes) {
        throw SourceError(SourceErrorCode::InvalidPath, "Missing resource snapshot");
    }
    const auto &ref = resource->reference;
    const auto &module = Module(ref.module);
    const auto provider = index_->Provider(module.provider);
    const auto &bytes = *resource->bytes;
    if (ref.provider != module.provider || ref.provider_instance != provider->Instance() ||
        bytes.provider != ref.provider || bytes.provider_instance != ref.provider_instance ||
        bytes.path != ref.path || bytes.digest != ref.content ||
        bytes.bytes.size() != ref.byte_size || ref.kind != ResourceKind::Binary ||
        ref.media_type != "application/octet-stream" || ref.container != bytes.metadata.container ||
        !WithinRoot(NormalizeSourcePath(ref.path), module.root)) {
        throw SourceError(SourceErrorCode::Changed,
                          "Resource belongs to a different source context");
    }
    VerifyManifest(module, stop);
    SourceLease current;
    try {
        current = provider->ReadBinary(ref.path, std::max<std::size_t>(1, ref.byte_size), stop);
    } catch (const SourceError &error) {
        if (error.Code() == SourceErrorCode::Budget || error.Code() == SourceErrorCode::Missing) {
            throw SourceError(SourceErrorCode::Changed, "Resource size or presence changed");
        }
        throw;
    }
    if (current->digest != ref.content || current->bytes.size() != ref.byte_size ||
        current->metadata != bytes.metadata) {
        throw SourceError(SourceErrorCode::Changed, "Resource content changed");
    }
    VerifyManifest(module, stop);
    CheckSourceCancellation(stop);
}
} // namespace prism::runtime
