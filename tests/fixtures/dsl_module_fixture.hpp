#pragma once
#include "prism/runtime/dsl_module_lock.hpp"
#include <cassert>
#include <functional>
#include <iostream>

namespace module_test {
using namespace prism::runtime;

template <typename F> void Reject(F operation, ModuleErrorCode code)
{
    try {
        operation();
    } catch (const ModuleError &error) {
        if (error.Code() != code) {
            std::cerr << error.what() << '\n';
        }
        assert(error.Code() == code);
        return;
    }
    assert(false);
}

inline ModuleBuildContext Context()
{
    return {DigestContent("test-only compiler identity"), {"Raster", "Text"}};
}

inline std::map<std::string, std::string> Files()
{
    return {
        {"app/ui/Main.prism", R"(import Prism.Controls as UI;
import org.example.widgets as Widgets;
import "./Local.prism" as Local;
const Private: Number = 8;
component Reusable(title: String) { UI.Text($title) }
export document Main { Widgets.Section(title: "Notes") }
export document Other { Local.Public() })"},
        {"app/ui/Local.prism", R"(import Prism.Controls as UI;
const Hidden: Number = 12;
export component Public() { UI.Text("Local") })"},
        {"app/Preview.prism", "Anything()"},
        {"widgets/prism.module.json",
         R"({"id":"org.example.widgets","requires":[{"module":"Prism.Controls"}],"exports":[{"name":"Section","kind":"component","source":"ui/Section.prism","symbol":"PublicSection"}],"resources":[{"authority":"org.example.widgets","source":"."}]})"},
        {"widgets/ui/Section.prism", R"(import Prism.Controls as UI;
component PrivateSection() { UI.Text("hidden") }
export component PublicSection(title: String) { UI.Text($title) })"}};
}

inline ModuleIndexLease Index(std::map<std::string, std::string> files = Files(),
                              SourceProviderId id = {"context-a"})
{
    ModuleIndexBuilder builder(StandardDslCatalog());
    builder.AddProvider(
        std::make_shared<const MemorySourceProvider>(id, std::move(files), "memory://same"));
    builder.AddSourceModule(id, "widgets/prism.module.json");
    return builder.Freeze();
}

inline ApplicationModule Application(SourceProviderId provider = {"context-a"})
{
    return {{"org.example.notes"}, provider, "app", {{"Prism.Controls"}, {"org.example.widgets"}}};
}

inline ResolvedModuleLease Graph(ModuleIndexLease index = Index(),
                                 std::string entry = "ui/Main.prism#Main")
{
    const ModuleEntryRequest request{"Master", std::move(entry)};
    return ResolveModules(std::move(index), Application(), std::span(&request, 1), Context());
}
} // namespace module_test
