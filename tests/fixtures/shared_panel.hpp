#pragma once

#include "prism/runtime/frontend_compilation.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace prism::tests {
inline std::string ReadPanelFixture(const std::filesystem::path &path)
{
    std::ifstream input(path, std::ios::binary);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

inline runtime::FrontendRequest PanelFixtureRequest(const std::filesystem::path &path)
{
    runtime::FrontendRequest request;
    request.application = {{"System.UI"}, {"panels"}, "", {{"Prism.Controls"}, {"Prism.Core"}}};
    request.entry = {"shared_panel", path.filename().string() + "#Default"};
    return request;
}

inline runtime::PreparedComponent PrepareSharedPanel(const std::filesystem::path &path)
{
    runtime::ModuleIndexBuilder builder(runtime::StandardDslCatalog());
    builder.AddProvider(std::make_shared<const runtime::DirectorySourceProvider>(
        runtime::SourceProviderId{"panels"},
        std::filesystem::absolute(path.parent_path()).string()));
    const auto candidate = runtime::PrepareFrontend(builder.Freeze(), PanelFixtureRequest(path));
    return std::get<runtime::PreparedComponent>(candidate.Payload());
}

// Deliberately modified test source still uses the real module compiler and typed models.
inline runtime::PreparedComponent PreparePanelSource(std::string source,
                                                     const std::filesystem::path &path)
{
    runtime::ModuleIndexBuilder builder(runtime::StandardDslCatalog());
    builder.AddProvider(std::make_shared<const runtime::MemorySourceProvider>(
        runtime::SourceProviderId{"panels"},
        std::map<std::string, std::string>{
            {path.filename().string(), std::move(source)},
            {"PanelMetrics.prism", ReadPanelFixture(path.parent_path() / "PanelMetrics.prism")}}));
    const auto candidate = runtime::PrepareFrontend(builder.Freeze(), PanelFixtureRequest(path));
    return std::get<runtime::PreparedComponent>(candidate.Payload());
}
} // namespace prism::tests
