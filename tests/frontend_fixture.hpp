#pragma once
#include "prism/launch/package.hpp"
#include "prism/runtime/frontend_compilation.hpp"
#include "prism/runtime/ui_install.hpp"
#include <filesystem>
#include <fstream>

namespace prism::test {
inline runtime::FrontendCandidate CompileFile(const std::filesystem::path &root, std::string file,
                                              runtime::FrontendKind kind)
{
    if (file.find('#') == file.npos) {
        file += "#Default";
    }
    runtime::ModuleIndexBuilder builder(runtime::StandardDslCatalog());
    builder.AddProvider(std::make_shared<const runtime::DirectorySourceProvider>(
        runtime::SourceProviderId{"app"}, root.string()));
    runtime::FrontendRequest request;
    request.application = {
        {"Test"}, {"app"}, "", {{"Prism.Controls"}, {"Prism.Core"}, {"Prism.Loading"}}};
    if (std::filesystem::exists(root / "manifest.json")) {
        std::ifstream input(root / "manifest.json");
        const std::string text{std::istreambuf_iterator<char>(input), {}};
        const auto manifest = launch::ParseManifest(text);
        request.application.id = {manifest.master.application};
        for (const auto &mount : manifest.master.resources) {
            request.application.resources.push_back({mount.authority, mount.source});
        }
    }
    request.entry = {"Entry", std::move(file)};
    request.kind = kind;
    return runtime::PrepareFrontend(builder.Freeze(), request);
}

inline runtime::BindingValues InitialBindings(const runtime::LoadPlan &plan)
{
    runtime::BindingValues values;
    for (const auto &binding : plan.bindings) {
        values.emplace(binding.name, binding.initial);
    }
    return values;
}

inline runtime::PreparedComponent ViewFile(const std::filesystem::path &root, std::string file)
{
    return std::get<runtime::PreparedComponent>(
        CompileFile(root, std::move(file), runtime::FrontendKind::View).Payload());
}

inline runtime::PreparedLayout LayoutFile(const std::filesystem::path &root, std::string file)
{
    return std::get<runtime::PreparedLayout>(
        CompileFile(root, std::move(file), runtime::FrontendKind::Layout).Payload());
}

inline runtime::LoadPlan PlanFile(const std::filesystem::path &root, std::string file)
{
    const auto candidate = CompileFile(root, std::move(file), runtime::FrontendKind::Loading);
    const auto &definition = std::get<runtime::LoadDefinition>(candidate.Payload());
    runtime::LoadPlan plan;
    plan.version = 2;
    plan.legacy = false;
    plan.source = candidate.Source();
    plan.package_root = root;
    plan.layout_path = definition.layout_path;
    plan.components = definition.components;
    plan.bindings = definition.bindings;
    plan.source_bytes = candidate.DslSourceBytes();
    return plan;
}
} // namespace prism::test
