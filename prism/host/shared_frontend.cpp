#include "prism/sdk/shared_frontend.hpp"
#include <stdexcept>

namespace prism::sdk {
runtime::FrontendTaskRequest SharedPanelFrontendRequest(const std::filesystem::path &root,
                                                        SharedPanel panel)
{
    std::string entry;
    switch (panel) {
    case SharedPanel::Feedback:
        entry = "owner-feedback-panel.prism";
        break;
    case SharedPanel::Task:
        entry = "owner-task-panel.prism";
        break;
    case SharedPanel::File:
        entry = "owner-file-panel.prism";
        break;
    default:
        throw std::invalid_argument("Invalid shared panel identity");
    }
    runtime::FrontendTaskRequest request;
    request.id = 1;
    request.limits = runtime::SmallFrontendTaskLimits();
    request.sources.package_root = root.string();
    request.sources.providers.push_back(
        runtime::FrontendDirectorySource{{"system-ui"}, root.string()});
    request.frontend.application = {
        {"System.UI"}, {"system-ui"}, "", {{"Prism.Controls"}, {"Prism.Core"}}};
    request.frontend.entry = {"shared_panel", entry + "#Default"};
    request.frontend.kind = runtime::FrontendKind::View;
    return request;
}

std::filesystem::path DefaultSharedUiRoot()
{
    return std::filesystem::canonical("/proc/self/exe").parent_path().parent_path() /
           "share/prism/ui";
}
} // namespace prism::sdk
