#include "prism/runtime/master_load_session.hpp"
#include "prism/sdk/package_frontend.hpp"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <poll.h>
#include <unistd.h>
using namespace prism;
using namespace runtime;
using namespace std::chrono_literals;

namespace {
struct Root {
    std::filesystem::path path;

    Root()
    {
        auto name =
            (std::filesystem::temp_directory_path() / "prism-package-frontend-XXXXXX").string();
        assert(mkdtemp(name.data()));
        path = name;
    }

    ~Root()
    {
        std::filesystem::remove_all(path);
    }
};

void Write(const std::filesystem::path &path, std::string_view text)
{
    std::ofstream out(path);
    out << text;
    assert(out.good());
}

TaskCompletion Take(TaskChannel &channel)
{
    const auto until = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < until) {
        if (auto result = channel.TakeCompletion()) {
            return std::move(*result);
        }
        pollfd fd{channel.Fd(), POLLIN, 0};
        assert(poll(&fd, 1, 10) >= 0);
    }
    assert(false);
    return {};
}

struct Gate {
    std::mutex mutex;
    std::condition_variable_any changed;
    unsigned entered{};
    bool release{};
};

struct GatedWork {
    TaskWork work;
    Gate *gate;

    std::shared_ptr<const TaskOutput> operator()(std::stop_token stop) const
    {
        {
            std::unique_lock lock(gate->mutex);
            ++gate->entered;
            gate->changed.notify_all();
            assert(gate->changed.wait_until(lock, stop, std::chrono::steady_clock::now() + 5s,
                                            [this] { return gate->release; }));
        }
        return work(stop);
    }
};

launch::AppPackage Package(const Root &root)
{
    launch::AppPackage package;
    package.root = root.path;
    package.manifest.master = {"App.Example",
                               "app",
                               "",
                               "Main.prism#Main",
                               launch::PackageFrontendKind::View,
                               {"Prism.Controls", "Prism.Core"},
                               {{"app", launch::PackageSourceKind::Directory, "."}},
                               {}};
    Write(root.path / "Main.prism", R"(import Prism.Controls as U;
export document Main { U.Text("Hello") })");
    return package;
}

void AdmissionAndConfinement()
{
    Root root, outside;
    const auto package = Package(root);
    auto budget = SessionTaskBudget::Create();
    TaskScheduler scheduler(budget);
    auto channel = scheduler.OpenChannel();
    Gate gate;
    for (std::uint64_t id : {1, 2}) {
        auto request = sdk::PackageFrontendRequest(package, package.manifest.master, "Main");
        request.id = id;
        auto task = MakeFrontendTask(std::move(request));
        assert(task.reserve_bytes > 84ULL * 1024 * 1024 &&
               task.reserve_bytes < 85ULL * 1024 * 1024);
        task.work = GatedWork{std::move(task.work), &gate};
        assert(channel->Submit(std::move(task)) == TaskSubmitResult::Accepted);
    }
    {
        std::unique_lock lock(gate.mutex);
        assert(gate.changed.wait_for(lock, 5s, [&gate] { return gate.entered == 2; }));
        assert(budget->Stats().active == 2);
        assert(budget->Stats().reserved_bytes < 170ULL * 1024 * 1024);
        gate.release = true;
        gate.changed.notify_all();
    }
    for (int i = 0; i != 2; ++i) {
        auto result = Take(*channel);
        assert(!result.error);
        auto prepared = std::dynamic_pointer_cast<const FrontendTaskOutput>(result.output);
        assert(prepared && prepared->Candidate() && !prepared->Diagnostic());
    }
    // These paths are accepted by the no-I/O factory, then rejected inside admitted work.
    std::filesystem::create_directory_symlink(outside.path, root.path / "escape");
    for (const auto &path : {"escape", "absent"}) {
        auto metadata = package.manifest.master;
        metadata.sources.front().path = path;
        auto request = sdk::PackageFrontendRequest(package, metadata, "Main");
        request.id = 3;
        assert(channel->Submit(MakeFrontendTask(std::move(request))) == TaskSubmitResult::Accepted);
        const auto result = Take(*channel);
        assert(!result.error);
        const auto output = std::dynamic_pointer_cast<const FrontendTaskOutput>(result.output);
        assert(output && output->Diagnostic() && !output->Candidate());
    }
    auto master = package.manifest.master;
    master.sources.front() = {"app", launch::PackageSourceKind::Pack, "missing.pack"};
    const auto preview = sdk::PackageFrontendRequest(package, package.manifest.master, "Preview");
    assert(channel->Submit(MakeFrontendTask(preview)) == TaskSubmitResult::Accepted);
    const auto result = Take(*channel);
    assert(std::dynamic_pointer_cast<const FrontendTaskOutput>(result.output)->Candidate());
    // Master-only missing source never enters Preview's source catalog.
    assert(sdk::PackageFrontendRequest(package, master, "Master").sources.providers.size() == 1);
}

void ProductionPackages(const std::filesystem::path &packages,
                        const std::filesystem::path &starter = {})
{
    auto scheduler = std::make_shared<TaskScheduler>();
    std::vector<std::filesystem::path> paths;
    for (const auto *name : {"prism_desktop", "prism_topbar", "prism_dock", "prism_layout_controls",
                             "demo_player", "demo_settings", "prism_notepad"}) {
        paths.push_back(packages / name);
    }
    if (!starter.empty()) {
        paths.push_back(starter);
    }
    for (const auto &path : paths) {
        const auto name = path.filename().string();
        launch::AppPackage package;
        if (path == starter) {
            package.root = std::filesystem::canonical(path);
            std::ifstream input(path / "manifest.json");
            package.manifest =
                launch::ParseManifest(std::string{std::istreambuf_iterator<char>(input), {}});
        } else {
            package = launch::LoadPackage(path);
        }
        if (package.manifest.preview) {
            MasterLoadSession preview(scheduler);
            assert(preview.Submit(
                       {{1, 1},
                        sdk::PackageFrontendRequest(package, *package.manifest.preview, "Preview"),
                        package.root}) == LoadSubmitResult::Accepted);
            const auto until = std::chrono::steady_clock::now() + 5s;
            bool done{};
            while (!done && std::chrono::steady_clock::now() < until) {
                if (auto result = preview.TakeCompletion()) {
                    if (result->diagnostic) {
                        std::cerr << name << ": " << result->diagnostic->message << '\n';
                    }
                    assert(result->prepared && !result->diagnostic);
                    done = true;
                }
                pollfd fd{preview.Fd(), POLLIN, 0};
                assert(poll(&fd, 1, 10) >= 0);
            }
            assert(done);
        }
        MasterLoadSession session(scheduler);
        assert(
            session.Submit({{1, 1},
                            sdk::PackageFrontendRequest(package, package.manifest.master, "Master"),
                            package.root}) == LoadSubmitResult::Accepted);
        std::optional<MasterLoadCompletion> result;
        const auto until = std::chrono::steady_clock::now() + 10s;
        while (!result && std::chrono::steady_clock::now() < until) {
            result = session.TakeCompletion();
            pollfd fd{session.Fd(), POLLIN, 0};
            assert(poll(&fd, 1, 10) >= 0);
        }
        assert(result);
        if (result->diagnostic) {
            std::cerr << name << ": " << result->diagnostic->message << '\n';
        }
        assert(result->prepared && !result->diagnostic);
        std::cout << name << " published\n";
    }
}
} // namespace

int main(int argc, char **argv)
{
    AdmissionAndConfinement();
    if (argc >= 2) {
        ProductionPackages(argv[1],
                           argc == 3 ? std::filesystem::path(argv[2]) : std::filesystem::path{});
    }
    std::cout << "Package frontend, isolated Preview, source confinement and dual real-work "
                 "admission passed\n";
}
