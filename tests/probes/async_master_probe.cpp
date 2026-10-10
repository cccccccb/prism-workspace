#include "prism/sdk/app_host.hpp"
#include "prism/theme/compiler.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>
using Host = prism::sdk::AppHost;
using prism::contracts::LaunchMilestone;
using namespace std::chrono_literals;

namespace {
void Require(bool value, const char *message)
{
    if (!value) {
        throw std::runtime_error(message);
    }
}

struct Recorder {
    Host *host{};
    std::thread::id owner{std::this_thread::get_id()};
    std::vector<prism::contracts::LaunchEvent> events;

    void Record(const prism::contracts::LaunchEvent &event)
    {
        Require(owner == std::this_thread::get_id(), "Milestone emitted off owner");
        if (event.milestone == LaunchMilestone::BackendReady && host) {
            Require(host->GetUiState().master_installed, "Business ready before Master install");
            if (host->GetUiState().preview_load.owner) {
                Require(host->GetUiState().preview_presented,
                        "Business ready before real Preview feedback");
            }
        }
        if (event.milestone == LaunchMilestone::Failed) {
            std::cerr << "Host failure " << unsigned(event.error) << ": " << event.detail << "\n";
        }
        events.push_back(event);
    }

    std::size_t Count(LaunchMilestone value) const
    {
        return std::count_if(events.begin(), events.end(),
                             [value](const auto &e) { return e.milestone == value; });
    }
};

prism::contracts::ThemeSnapshot Theme(std::uint64_t generation, const std::filesystem::path &themes)
{
    auto theme = prism::theme::LoadTheme(themes, "square", generation, "light");
    theme.id = "async-probe";
    theme.name = "Async Master probe";
    theme.generation = generation;
    theme.colors.push_back({"foreground", {235, 240, 250, 255}});
    theme.colors.push_back({"after_control", {160, 210, 250, 255}});
    prism::contracts::ThemeMaterial material;
    material.name = "probe";
    material.backdrop_blur = 6;
    material.tint = {0, 0, 0, 20};
    theme.materials.push_back(material);
    return theme;
}

std::uint64_t RegisterLaunch(std::string_view)
{
    return 9;
}

std::uint64_t RegisterInstances()
{
    return 9;
}

void Scenario(const std::string &socket, const std::filesystem::path &path,
              const std::filesystem::path &themes)
{
    Recorder recorder;
    prism::sdk::HostConfig config;
    config.socket = socket;
    if (path.filename() == "bad-system-panel") {
        config.system_ui_root = path / "missing-system-resources";
    }
    config.initial_theme = Theme(1, themes);
    config.on_event = std::bind_front(&Recorder::Record, &recorder);
    config.launch_app = RegisterLaunch;
    config.subscribe_instances = RegisterInstances;
    config.install_limits.nodes_per_turn = 2;
    config.install_limits.images_per_turn = 1;
    Host host(std::move(config));
    recorder.host = &host;
    const auto package = prism::launch::LoadPackage(path);
    Require(host.Bind(package), "Bind rejected valid metadata");
    Require(!host.GetUiState().preview_submitted && !host.GetUiState().master_installed,
            "Bind synchronously parsed/installed UI");
    const auto name = path.filename().string();
    const bool cancel = name.starts_with("cancel-");
    const bool cancel_deferred = name == "graph-cancel-deferred";
    if (cancel) {
        host.Close();
        Require(!host.GetUiState().master_installed &&
                    !recorder.Count(LaunchMilestone::BackendReady),
                "Cancelled startup installed Master/business");
        std::cout << "scenario=" << name << " passed\n";
        return;
    }
    const bool failure = name.starts_with("bad-") || name == "graph-bad-source" ||
                         name == "graph-bad-image" || name == "graph-bad-effects";
    const bool late_failure = name == "graph-late-bad-image" || name == "graph-late-bad-theme" ||
                              name == "graph-batch-failure";
    const auto until = std::chrono::steady_clock::now() + 8s;
    bool done{};
    while (std::chrono::steady_clock::now() < until) {
        const bool pumped = host.Pump(20);
        const auto ui = host.GetUiState();
        if (failure && !pumped) {
            Require(ui.failed && ui.master_diagnostic && !ui.master_installed &&
                        !recorder.Count(LaunchMilestone::BackendReady),
                    "Failed UI started business");
            Require(!package.manifest.preview || ui.preview_presented,
                    "Failure lost Preview presentation");
            done = true;
            break;
        }
        Require(pumped, "Host failed during normal lifecycle");
        if (ui.master_presented && recorder.Count(LaunchMilestone::BackendReady)) {
            Require(ui.master_installed && ui.master_submitted, "No actual Master submission");
            if (cancel_deferred) {
                host.Close();
                done = true;
                break;
            }
            if (late_failure ? ui.deferred_rejected > 0
                             : (!name.starts_with("graph-") || ui.deferred_installed == 1)) {
                done = true;
                break;
            }
        }
    }
    Require(done, "Host lifecycle timed out");
    Require(recorder.Count(LaunchMilestone::FirstPresented) == 1,
            "First presentation repeated or missing");
    if (!failure && !cancel_deferred) {
        Require(recorder.Count(LaunchMilestone::BackendReady) == 1, "Business readiness repeated");
        Require(host.ApplyTheme(Theme(2, themes)), "Theme replacement failed");
        host.DeliverLaunchEvent({{9}, {10}, 1, LaunchMilestone::Activated});
        for (int turn = 0; turn != 5; ++turn) {
            Require(host.Pump(10), "Control pump failed");
        }
    }
    host.Close();
    std::cout << "scenario=" << name << " passed\n";
}
} // namespace

int main(int argc, char **argv)
{
    try {
        Require(argc == 3 || argc == 5,
                "Usage: async_master_probe socket packages [--mode all|view|graph]");
        const auto themes =
            std::filesystem::canonical(argv[0]).parent_path().parent_path() / "share/prism/themes";
        const std::string mode = argc == 5 ? argv[4] : "all";
        Require(mode == "all" || mode == "view" || mode == "graph", "Invalid mode");
        if (mode != "graph") {
            for (const auto *name :
                 {"preview", "master-only", "default-compiler", "control-priority", "bad-semantic",
                  "bad-syntax", "bad-read", "bad-system-panel", "cancel-preview",
                  "cancel-master-only", "cancel-install"}) {
                Scenario(argv[1], std::filesystem::path(argv[2]) / name, themes);
            }
        }
        if (mode != "view") {
            for (const auto *name :
                 {"graph-critical", "graph-bad-source", "graph-bad-image", "graph-bad-effects",
                  "graph-late-bad-image", "graph-late-bad-theme", "graph-batch-failure",
                  "graph-cancel-deferred"}) {
                Scenario(argv[1], std::filesystem::path(argv[2]) / name, themes);
            }
        }
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "async_master_probe: " << error.what() << '\n';
        return 1;
    }
}
