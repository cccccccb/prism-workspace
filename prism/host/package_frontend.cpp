#include "prism/sdk/package_frontend.hpp"

namespace prism::sdk {
runtime::FrontendTaskRequest PackageFrontendRequest(const launch::AppPackage &package,
                                                    const launch::PackageFrontend &stage,
                                                    std::string role)
{
    runtime::FrontendTaskRequest request;
    request.id = 1;
    request.limits = runtime::SmallFrontendTaskLimits();
    request.sources.package_root = package.root.string();
    request.frontend.application = {{stage.application}, {stage.provider}, stage.root, {}};
    for (const auto &dependency : stage.dependencies) {
        request.frontend.application.dependencies.push_back({dependency});
    }
    for (const auto &mount : stage.resources) {
        request.frontend.application.resources.push_back({mount.authority, mount.source});
    }
    request.frontend.entry = {std::move(role), stage.entry};
    request.frontend.kind = stage.kind == launch::PackageFrontendKind::View
                                ? runtime::FrontendKind::View
                                : runtime::FrontendKind::Loading;
    for (const auto &source : stage.sources) {
        const auto path = (package.root / source.path).lexically_normal().string();
        if (source.kind == launch::PackageSourceKind::Directory) {
            request.sources.providers.push_back(
                runtime::FrontendDirectorySource{{source.id}, path});
        } else {
            request.sources.providers.push_back(runtime::FrontendPackSource{{source.id}, path});
        }
    }
    for (const auto &module : stage.modules) {
        request.sources.modules.push_back({{module.provider}, module.manifest});
    }
    return request;
}
} // namespace prism::sdk
