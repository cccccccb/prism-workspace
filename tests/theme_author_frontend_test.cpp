#include "fixtures/resource_root.hpp"
#include "prism/runtime/dsl_module.hpp"
#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <unistd.h>

using namespace prism;
namespace fs = std::filesystem;

namespace {
struct Workspace {
    fs::path root = fs::temp_directory_path() / ("prism-author-" + std::to_string(getpid()));

    Workspace()
    {
        fs::create_directories(root / "themes/glass");
        fs::create_directories(root / "motions/prism");
    }

    ~Workspace()
    {
        std::error_code error;
        fs::remove_all(root, error);
    }

    void Write(const fs::path &path, std::string_view source) const
    {
        std::ofstream stream(root / path, std::ios::binary);
        stream << source;
        assert(stream.good());
    }
};

std::string Read(const fs::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    assert(stream);
    return {std::istreambuf_iterator<char>(stream), {}};
}

std::string Replace(std::string source, std::string_view before, std::string_view after)
{
    const auto at = source.find(before);
    assert(at != source.npos);
    source.replace(at, before.size(), after);
    return source;
}

template <typename F> void Reject(F operation)
{
    try {
        operation();
    } catch (const std::exception &) {
        return;
    }
    assert(false);
}

void CheckAuthorEntries(const std::string &theme_source, const std::string &motion_source)
{
    const auto motion = theme::CompileMotion(motion_source);
    assert(theme::PrepareTheme(theme_source).Id() == "glass");
    assert(theme::CompileTheme(theme_source, 7, "dark", &motion).generation == 7);
    Reject([&] { theme::PrepareTheme(motion_source); });
    Reject([&] { theme::PrepareMotion(theme_source); });
    Reject([&] { theme::PrepareMotion(Replace(motion_source, "Default", "Hidden")); });
    Reject([] { theme::PrepareMotion("MotionSet(\"legacy\") {}"); });
    Reject([] { theme::PrepareTheme("Theme(\"legacy\") {}"); });
    Reject([&] {
        theme::PrepareMotion(Replace(motion_source, "durationMs: 240", "durationMs: $dynamic"));
    });
    Reject([&] {
        theme::PrepareMotion(Replace(motion_source, "durationMs: 240", "unknownDuration: 240"));
    });
}

void CheckImportedPackages(const std::string &theme_source, const std::string &motion_source)
{
    Workspace workspace;
    const auto imported_theme =
        Replace(Replace(theme_source, "import Prism.Theme as D;",
                        "import Prism.Theme as D; import \"./Values.prism\" as V;"),
                "D.Number(\"outer_gap\", value: 14)", "D.Number(\"outer_gap\", value: V.Gap)");
    const auto imported_motion =
        Replace(Replace(motion_source, "import Prism.Motion as D;",
                        "import Prism.Motion as D; import \"./Values.prism\" as V;"),
                "durationMs: 240, easing: \"easeInOutCubic\"",
                "durationMs: V.Duration, easing: D.Easing.EaseInOutCubic");
    workspace.Write("themes/glass/theme.prism", imported_theme);
    workspace.Write("themes/glass/Values.prism",
                    "import Prism.Core as C; export const Gap: C.Number = 21;");
    workspace.Write("themes/glass/Unreferenced.prism", "invalid syntax !");
    workspace.Write("motions/prism/motion.prism", imported_motion);
    workspace.Write("motions/prism/Values.prism",
                    "import Prism.Core as C; export const Duration: C.Number = 333;");
    auto result = theme::LoadTheme(workspace.root / "themes", "glass", 9, "light");
    assert(result.layout.outer_gap == 21 && result.generation == 9);
    assert(contracts::FindMotion(result.motion, "window.geometry")->duration_ms == 333);
    assert(theme::LoadMotion(workspace.root / "motions", "prism") == result.motion);
    // A string entry has no implicit filesystem access, even when the files exist.
    Reject([&] { theme::PrepareTheme(imported_theme); });
    Reject([&] { theme::PrepareMotion(imported_motion); });

    workspace.Write("themes/glass/Values.prism",
                    "import Prism.Core as C; export const Gap: C.Number = 25;");
    assert(theme::LoadTheme(workspace.root / "themes", "glass").layout.outer_gap == 25);
    workspace.Write("themes/glass/Values.prism",
                    "import Prism.Core as C; const Gap: C.Number = 25;");
    Reject([&] { theme::LoadTheme(workspace.root / "themes", "glass"); });
    workspace.Write("themes/glass/Values.prism", std::string(65535, ' '));
    Reject([&] { theme::LoadTheme(workspace.root / "themes", "glass"); });

    fs::remove(workspace.root / "themes/glass/Values.prism");
    Reject([&] { theme::LoadTheme(workspace.root / "themes", "glass"); });
    workspace.Write("themes/glass/theme.prism",
                    Replace(imported_theme, "./Values.prism", "../Values.prism"));
    Reject([&] { theme::LoadTheme(workspace.root / "themes", "glass"); });
    workspace.Write("themes/glass/theme.prism", imported_theme);
    workspace.Write("themes/Values.prism",
                    "import Prism.Core as C; export const Gap: C.Number = 30;");
    fs::create_symlink("../Values.prism", workspace.root / "themes/glass/Values.prism");
    Reject([&] { theme::LoadTheme(workspace.root / "themes", "glass"); });
    fs::create_directory_symlink("glass", workspace.root / "themes/alias");
    Reject([&] { theme::LoadTheme(workspace.root / "themes", "alias"); });
    Reject([&] { theme::LoadMotion(workspace.root / "motions", "../prism"); });
}
} // namespace

int main()
{
    const auto root = tests::ResourceRoot();
    const auto theme_source = Read(root / "themes/glass/theme.prism");
    const auto motion_source = Read(root / "motions/prism/motion.prism");
    CheckAuthorEntries(theme_source, motion_source);
    CheckImportedPackages(theme_source, motion_source);
}
