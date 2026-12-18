#include "test_support.hpp"

#include "prism/lumen/compiler.hpp"
#include "prism/lumen/runtime.hpp"
#include "prism/runtime/display_list_builder.hpp"
#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/scene.hpp"
#include "prism/theme/compiler.hpp"

#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

namespace {

static prism::runtime::ShapedText DummyShape(std::string_view text, double size)
{
    prism::runtime::ShapedText shaped;
    shaped.width = static_cast<double>(text.size()) * (size * 0.5);
    shaped.height = size * 1.2;
    return shaped;
}

} // namespace

int main()
{
    const std::filesystem::path root(PRISM_WORKSPACE_ROOT);
    const auto compiled = prism::lumen::CompileFile(root / "prism-notepad" / "app.prism");
    auto ir = std::make_shared<const prism::ir::CompiledPackageIR>(std::move(compiled.ir));

    prism::lumen::LumenSession session;
    std::vector<prism::lumen::ContractSlotSpec> slots;
    for (const auto &s : ir->slots) {
        if (s.is_local) {
            continue;
        }
        const std::string sname =
            s.struct_layout != prism::ir::kInvalidIndex
                ? std::string(ir->String(ir->struct_layouts[s.struct_layout].name))
                : std::string{};
        slots.push_back({std::string(ir->String(s.name)), s.type, sname});
    }

    std::vector<prism::lumen::ContractActionSpec> actions;
    for (const auto &a : ir->actions) {
        actions.push_back({std::string(ir->String(a.name)), a.params.count});
    }

    session.RegisterModuleSchema(std::move(slots), std::move(actions));
    const auto bind = session.InstallIR(ir);
    PRISM_CHECK(bind.ok && bind.bound_slots == 10 && bind.bound_actions == 11);

    // 1. Atomic state batch + EvaluateDirtyPatches fast path.
    session.BeginStateBatch();
    PRISM_CHECK(session.SetModuleScalar(0, std::string("Notes.md")));
    PRISM_CHECK(session.SetModuleScalar(2, std::string("Saved")));
    PRISM_CHECK(session.SetModuleScalar(3, std::string("12 lines · UTF-8")));
    const auto delta = session.CommitStateBatch();
    PRISM_CHECK(!delta.structure_changed);
    const auto patches = session.EvaluateDirtyPatches(delta);
    PRISM_CHECK(!patches.empty());

    // 2. Low-token SemanticSnapshot JSON projection.
    const auto snap = session.CaptureSemanticSnapshot(900.0, 640.0);
    const std::string snap_json = prism::lumen::FormatSemanticSnapshotJson(snap);
    PRISM_CHECK(snap.nodes.size() >= 15);
    PRISM_CHECK(snap_json.size() < 2048);

    // 3. HotReload preserving live StateStore + atomic rollback on type conflict.
    const char *kAiFocusSource = R"(
app Notepad {
    state {
        title: string = ""
        status: string = ""
    }
    layout {
        Card(padding: 16) {
            VStack(spacing: 8) {
                Text(state.title, font: 18)
                Text(state.status, font: 12)
            }
        }
    }
}
)";
    const auto reload_ok = session.HotReloadSource(kAiFocusSource, "<ai-focus>");
    PRISM_CHECK(reload_ok.ok);
    PRISM_CHECK(std::get<std::string>(session.State().Scalar(0)) == "Notes.md");
    PRISM_CHECK(std::get<std::string>(session.State().Scalar(1)) == "Saved");

    const char *kBadSource = R"(
app Notepad {
    state {
        status: number = 0
    }
    layout {
        Card(padding: 8) { Text("bad") }
    }
}
)";
    const auto reload_bad = session.HotReloadSource(kBadSource, "<conflict>");
    PRISM_CHECK(!reload_bad.ok);
    PRISM_CHECK(std::get<std::string>(session.State().Scalar(1)) == "Saved");

    // 4. Materialize Blueprint -> Scene -> RenderTree -> DisplayListBuilder (O(1) subtree skip).
    PRISM_CHECK(session.InstallIR(ir).ok);
    auto bp = session.BuildBlueprint(900.0, 640.0);
    const auto theme = prism::theme::LoadTheme(root / "resources" / "themes", "glass", 1, "dark");
    prism::runtime::Scene scene(std::move(bp), &DummyShape, prism::contracts::ResourceId{1}, theme);
    scene.SetViewport({900.0, 640.0});

    const auto list1 = scene.Build(prism::contracts::WindowId{1});
    PRISM_CHECK(list1.has_value() && !list1->commands.empty());
    const auto list2 = scene.Build(prism::contracts::WindowId{1});
    PRISM_CHECK(!list2.has_value());

    std::cout << "prism_lumen_runtime_test: runtime, HotReload, SemanticSnapshot, and Scene "
                 "subtree cache verified\n";
    return 0;
}
