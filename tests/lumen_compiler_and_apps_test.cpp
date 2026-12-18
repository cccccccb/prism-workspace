#include "test_support.hpp"

#include "prism/launch/package.hpp"
#include "prism/lumen/compiler.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string_view>
#include <unistd.h>

namespace {

struct AppSpec {
    std::string_view dir;
    std::string_view entry;
    std::string_view cpp_ns;
    bool has_video_surface{false};
};

constexpr std::array<AppSpec, 7> kWorkspaceApps = {{
    {"prism-desktop", "ui/desktop.prism", "prism::desktop", false},
    {"prism-topbar", "ui/topbar.prism", "prism::topbar", false},
    {"prism-dock", "ui/dock.prism", "prism::dock", false},
    {"prism-layout-controls", "ui/handle.prism", "prism::layout_controls", false},
    {"prism-notepad", "app.prism", "prism::notepad", false},
    {"demos/demo_settings", "app.prism", "prism::settings", false},
    {"demos/demo_player", "app.prism", "prism::player", true},
}};

} // namespace

int main()
{
    const std::filesystem::path root(PRISM_WORKSPACE_ROOT);
    const std::filesystem::path tmp_dir =
        std::filesystem::temp_directory_path() / ("prism_lumen_test_" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::create_directories(tmp_dir, ec);

    for (const auto &app : kWorkspaceApps) {
        const std::filesystem::path app_dir = root / app.dir;
        const std::filesystem::path entry_path = app_dir / app.entry;

        // 1. Validate streamlined Lumen manifest.json.
        std::ifstream manifest_in(app_dir / "manifest.json");
        PRISM_CHECK(static_cast<bool>(manifest_in));
        std::ostringstream manifest_buf;
        manifest_buf << manifest_in.rdbuf();
        const auto manifest = prism::launch::ParseManifest(manifest_buf.str());
        PRISM_CHECK(manifest.lumen_ui.has_value());
        PRISM_CHECK(manifest.lumen_ui->entry == app.entry);

        // 2. Compile Lumen entry to Typed IR.
        const auto compiled = prism::lumen::CompileFile(entry_path);
        PRISM_CHECK(!compiled.ir.nodes.empty());
        PRISM_CHECK(!compiled.ir.chunks.empty());

        // 3. Round-trip .pir binary serialization and verify digest identity.
        const std::filesystem::path pir_path = tmp_dir / (manifest.app_id + ".pir");
        prism::test::WritePirFile(compiled.ir, pir_path);
        const auto reloaded = prism::test::ReadPirFile(pir_path);
        PRISM_CHECK(reloaded.nodes.size() == compiled.ir.nodes.size());
        PRISM_CHECK(reloaded.chunks.size() == compiled.ir.chunks.size());
        PRISM_CHECK(reloaded.slots.size() == compiled.ir.slots.size());
        PRISM_CHECK(reloaded.actions.size() == compiled.ir.actions.size());
        PRISM_CHECK(reloaded.content_digest == compiled.ir.content_digest);

        // 4. Verify VideoSurface is never admitted into Skia PaintLayerCache.
        if (app.has_video_surface) {
            bool saw_video = false;
            for (const auto &node : reloaded.nodes) {
                if (node.kind == prism::ir::ControlKind::VideoSurface) {
                    saw_video = true;
                    PRISM_CHECK(node.purity == prism::ir::Purity::Dynamic);
                    PRISM_CHECK(node.chunk_id < reloaded.chunks.size());
                    PRISM_CHECK(reloaded.chunks[node.chunk_id].cache_hint ==
                                prism::ir::CacheEligibility::None);
                }
            }
            PRISM_CHECK(saw_video);
        }

        // 5. Verify C++ contract emitter produces StateWriter & ActionDecoder.
        const std::string header = prism::lumen::EmitCppContractHeader(reloaded, app.cpp_ns);
        PRISM_CHECK(header.find("class StateWriter") != std::string::npos);
        PRISM_CHECK(header.find("struct ActionDecoder") != std::string::npos);
        PRISM_CHECK(header.find("struct Contract") != std::string::npos);
    }

    std::filesystem::remove_all(tmp_dir, ec);
    std::cout << "prism_lumen_compiler_test: 7/7 workspace Lumen apps verified\n";
    return 0;
}
