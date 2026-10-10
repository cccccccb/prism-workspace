#include "prism/runtime/dsl_module_lock.hpp"
#include "retained_bytes_p.hpp"

namespace prism::runtime {
namespace {
using namespace retained_detail;

std::uint64_t Mounts(const std::vector<ModuleResourceMount> &mounts) noexcept
{
    auto bytes = Storage(mounts);
    for (const auto &mount : mounts) {
        bytes += Text(mount.authority) + Text(mount.source);
    }
    return bytes;
}

std::uint64_t Dependencies(const std::vector<ModuleId> &dependencies) noexcept
{
    auto bytes = Storage(dependencies);
    for (const auto &id : dependencies) {
        bytes += Text(id.value);
    }
    return bytes;
}
} // namespace

std::uint64_t ModuleIndex::RetainedBytes() const noexcept
{
    auto bytes = sizeof(ModuleIndex) + shared_bytes;
    for (const auto &[id, provider] : providers_) {
        bytes += sizeof(decltype(providers_)::value_type) + map_node_bytes + Text(id.value) +
                 provider->RetainedBytes();
    }
    for (const auto &[id, module] : modules_) {
        bytes += sizeof(decltype(modules_)::value_type) + map_node_bytes + Text(id.value) +
                 Text(module.id.value) + Text(module.provider.value) + Text(module.root) +
                 Dependencies(module.dependencies) + Mounts(module.resources) +
                 Storage(module.exports);
        if (module.manifest_source) {
            bytes += module.manifest_source->RetainedBytes();
        }
        for (const auto &item : module.exports) {
            bytes += Text(item.name) + Text(item.source) + Text(item.symbol);
        }
    }
    return bytes;
}

std::uint64_t ModuleIndexBuilder::RetainedBytes() const noexcept
{
    return index_.RetainedBytes();
}

std::uint64_t ModuleContentLock::RetainedBytes() const noexcept
{
    auto bytes = sizeof(ModuleContentLock) + Texts(capabilities) + Storage(modules) +
                 Storage(sources) + Storage(imports) + Storage(entries) + Storage(data);
    for (const auto &module : modules) {
        bytes += Text(module.id.value) + Text(module.provider.value) + Text(module.root) +
                 Dependencies(module.dependencies) + Storage(module.exports) +
                 Mounts(module.resources);
        for (const auto &item : module.exports) {
            bytes += Text(item.name) + Text(item.path) + Text(item.symbol);
        }
    }
    for (const auto &source : sources) {
        bytes += Text(source.module.value) + Text(source.provider.value) + Text(source.path) +
                 Text(source.uri) + Text(source.metadata.media_type);
    }
    for (const auto &item : imports) {
        bytes += Text(item.from_module.value) + Text(item.from_path) + Text(item.alias) +
                 Text(item.to_module.value) + Text(item.to_path);
    }
    for (const auto &item : entries) {
        bytes += Text(item.role) + Text(item.module.value) + Text(item.path) + Text(item.symbol);
    }
    for (const auto &item : data) {
        bytes += Text(item.module.value) + Text(item.provider.value) + Text(item.path) +
                 Text(item.media_type) + Text(item.metadata.media_type);
    }
    return bytes;
}
} // namespace prism::runtime
