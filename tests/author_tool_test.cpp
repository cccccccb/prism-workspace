#include "prism/runtime/resource_pack.hpp"
#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char **environ;
using namespace prism::runtime;
namespace fs = std::filesystem;

namespace {
struct Root {
    fs::path path;

    Root()
    {
        auto pattern = (fs::temp_directory_path() / "prism-author-tool-XXXXXX").string();
        assert(mkdtemp(pattern.data()));
        path = pattern;
    }

    ~Root()
    {
        fs::remove_all(path);
    }
};

void Write(const fs::path &path, std::string_view bytes)
{
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), bytes.size());
    assert(output.good());
}

std::string Read(const fs::path &path)
{
    std::ifstream input(path, std::ios::binary);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}

int Run(const std::string &tool, std::vector<std::string> args, const fs::path &output)
{
    args.insert(args.begin(), tool);
    std::vector<char *> argv;
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    assert(posix_spawn_file_actions_init(&actions) == 0);
    assert(posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, output.c_str(),
                                            O_WRONLY | O_CREAT | O_TRUNC, 0600) == 0);
    assert(posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO) == 0);
    pid_t pid{};
    assert(posix_spawn(&pid, tool.c_str(), &actions, nullptr, argv.data(), environ) == 0);
    assert(posix_spawn_file_actions_destroy(&actions) == 0);
    int status{};
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
    return WEXITSTATUS(status);
}

void CheckApplication(const std::string &tool, const fs::path &starter)
{
    Root root;
    const auto package = root.path / "package";
    fs::copy(starter, package, fs::copy_options::recursive);
    // Offline validation checks the package path, never executes its business module.
    Write(package / "counter.so", "not a dynamic library");
    const auto output = root.path / "report.json";
    const auto manifest_source = Read(package / "manifest.json");
    assert(Run(tool, {"check-app", package.string()}, output) == 0);
    const auto report = nlohmann::json::parse(Read(output));
    assert(report.at("scope") == "cpu_frontend" && report.at("id") == "counter_app");
    assert(report.at("critical") == 2 && report.at("deferred") == 1);
    assert(report.at("entries").size() == 6);
    assert(report.at("implementation_digest").get<std::string>().size() == 64);
    assert(Read(package / "manifest.json") == manifest_source);
    assert(Read(package / "counter.so") == "not a dynamic library");

    // Deferred entries are checked, rather than mistaking critical readiness for a full check.
    const auto detail = package / "ui/detail.prism";
    const auto original_detail = Read(detail);
    Write(detail, "import Prism.Controls as U; export document Default { U.Text($undeclared) }");
    assert(Run(tool, {"check-app", package.string()}, output) == 1);
    Write(detail, original_detail);
    fs::remove(detail);
    assert(Run(tool, {"check-app", package.string()}, output) == 1);
    Write(detail, original_detail);

    const auto layout = package / "layout.prism";
    const auto original_layout = Read(layout);
    Write(layout, "import Prism.Controls as U; export document Default { U.Card {} }");
    assert(Run(tool, {"check-app", package.string()}, output) == 1);
    Write(layout, original_layout);

    auto manifest = nlohmann::json::parse(manifest_source);
    manifest["frontend"]["master"]["entry"] = "master.prism#Private";
    Write(package / "manifest.json", manifest.dump());
    assert(Run(tool, {"check-app", package.string()}, output) == 1);
    Write(package / "manifest.json", manifest_source);

    const auto controls = package / "ui/controls.prism";
    const auto original_controls = Read(controls);
    const auto escaped = root.path / "escape.prism";
    Write(escaped, original_controls);
    fs::remove(controls);
    fs::create_symlink(escaped, controls);
    assert(Run(tool, {"check-app", package.string()}, output) == 1);
    fs::remove(controls);
    Write(controls, original_controls);

    // Same command accepts read-only resource-pack sources through the existing Provider.
    const auto packed = BuildResourcePack(
        {{"Main.prism", SourceEntryKind::Text, "text/x-prism",
          "import Prism.Controls as U; import \"./Part.prism\" as P; "
          "export document Default { U.Card { P.Part() } }"},
         {"Part.prism", SourceEntryKind::Text, "text/x-prism",
          "import Prism.Controls as U; export component Part() { U.Text(\"Packed\") }"}});
    Write(package / "ui.prismres", packed);
    manifest = nlohmann::json::parse(manifest_source);
    manifest["frontend"].erase("preview");
    auto &master = manifest["frontend"]["master"];
    master["kind"] = "view";
    master["entry"] = "Main.prism#Default";
    master["sources"] = {{{"id", "app"}, {"kind", "pack"}, {"path", "ui.prismres"}}};
    master["resources"] = nlohmann::json::array();
    Write(package / "manifest.json", manifest.dump());
    assert(Run(tool, {"check-app", package.string()}, output) == 0);
    Write(package / "ui.prismres", packed + "corrupt");
    assert(Run(tool, {"check-app", package.string()}, output) == 1);
}

void CheckAuthors(const std::string &tool, const fs::path &resources)
{
    Root root;
    const auto output = root.path / "report.json";
    for (const auto &id : {"glass", "square", "translucent", "transparent"}) {
        for (const auto &scheme : {"dark", "light"}) {
            assert(Run(tool, {"check-theme", (resources / "themes").string(), id, scheme},
                       output) == 0);
            const auto report = nlohmann::json::parse(Read(output));
            assert(report.at("kind") == "theme" && report.at("id") == id);
        }
    }
    for (const auto &id : {"prism", "instant", "subtle"}) {
        assert(Run(tool, {"check-motion", (resources / "motions").string(), id}, output) == 0);
    }
    assert(Run(tool, {"check-theme", (resources / "themes").string(), "glass", "invalid"},
               output) == 1);
    assert(Run(tool, {"check-motion", (resources / "motions").string(), "missing"}, output) == 1);
    assert(Run(tool, {"check-app", (root.path / "missing").string()}, output) == 1);
    assert(Run(tool, {}, output) == 2);
    assert(Run(tool, {"check-app", root.path.string(), "extra"}, output) == 2);
}
} // namespace

int main(int argc, char **argv)
{
    assert(argc == 4);
    CheckApplication(argv[1], argv[2]);
    CheckAuthors(argv[1], argv[3]);
}
