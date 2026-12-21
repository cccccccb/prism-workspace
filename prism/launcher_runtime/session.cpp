#include "session_manifest_p.hpp"
#include "session_orchestrator_p.hpp"

#include "prism/host/event_wait.hpp"
#include "prism/wm/render_policy.hpp"

#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <sys/prctl.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kOptWm = "--wm";
constexpr std::string_view kOptLauncher = "--launcher";
constexpr std::string_view kOptAppsRoot = "--apps-root";
constexpr std::string_view kOptThemesRoot = "--themes-root";
constexpr std::string_view kOptTheme = "--theme";
constexpr std::string_view kOptColorScheme = "--color-scheme";
constexpr std::string_view kOptScanout = "--scanout";
constexpr std::string_view kOptServicesDir = "--services-dir";
constexpr std::string_view kOptOverrideExec = "--override-exec";
constexpr std::string_view kDefaultTheme = "glass";
constexpr std::string_view kDefaultColorScheme = "dark";
constexpr std::string_view kDefaultWaylandDisplay = "wayland-prism-0";
constexpr std::string_view kServiceIdWm = "wm";
constexpr std::string_view kServiceIdLauncher = "launcher";

struct SessionOptions {
    std::filesystem::path apps_root;
    std::filesystem::path themes_root;
    std::filesystem::path explicit_services_dir;
    std::string theme_id{kDefaultTheme};
    std::string color_scheme{kDefaultColorScheme};
    prism::wm::ScanoutPolicy scanout{prism::wm::ScanoutPolicy::Auto};
    std::map<std::string, std::filesystem::path> exec_overrides;
};

bool ParseOverrideArg(std::string_view value, std::string &out_id, std::filesystem::path &out_path)
{
    const std::size_t eq = value.find('=');
    if (eq == std::string_view::npos || eq == 0U || eq + 1U >= value.size()) {
        return false;
    }

    out_id = std::string(value.substr(0, eq));
    out_path = std::filesystem::path(value.substr(eq + 1U));
    return true;
}

bool ParseSessionOptions(int argc, char **argv, const std::filesystem::path &share,
                         SessionOptions &opts)
{
    opts.apps_root = share / "apps";
    opts.themes_root = share / "themes";
    bool scanout_seen = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (++i >= argc) {
            return false;
        }

        if (option == kOptWm) {
            opts.exec_overrides[std::string(kServiceIdWm)] = argv[i];
        } else if (option == kOptLauncher) {
            opts.exec_overrides[std::string(kServiceIdLauncher)] = argv[i];
        } else if (option == kOptAppsRoot) {
            opts.apps_root = argv[i];
        } else if (option == kOptThemesRoot) {
            opts.themes_root = argv[i];
        } else if (option == kOptTheme) {
            opts.theme_id = argv[i];
        } else if (option == kOptColorScheme) {
            opts.color_scheme = argv[i];
        } else if (option == kOptServicesDir) {
            opts.explicit_services_dir = argv[i];
        } else if (option == kOptOverrideExec) {
            std::string svc_id;
            std::filesystem::path svc_exec;
            if (!ParseOverrideArg(argv[i], svc_id, svc_exec)) {
                return false;
            }
            opts.exec_overrides[std::move(svc_id)] = std::move(svc_exec);
        } else if (option == kOptScanout) {
            const auto policy = prism::wm::ParseScanoutPolicy(argv[i]);
            if (scanout_seen || !policy) {
                return false;
            }
            opts.scanout = *policy;
            scanout_seen = true;
        } else {
            return false;
        }
    }

    return true;
}

} // namespace

int main(int argc, char **argv)
{
    const auto bin = std::filesystem::canonical("/proc/self/exe").parent_path();
    const auto share = bin.parent_path() / "share/prism";

    SessionOptions opts;
    if (!ParseSessionOptions(argc, argv, share, opts)) {
        return 2;
    }

    const prism::session::SessionVariables vars{
        bin.string(),
        share.string(),
        opts.apps_root.string(),
        opts.themes_root.string(),
        opts.theme_id,
        opts.color_scheme,
        std::string(prism::wm::ScanoutPolicyName(opts.scanout)),
        std::to_string(::getpid()),
        std::string(kDefaultWaylandDisplay),
    };

    const auto services_dir =
        prism::session::ResolveServicesDirectory(bin, opts.explicit_services_dir);
    std::vector<prism::session::SessionServiceSpec> specs;
    std::string load_diag;
    if (!prism::session::LoadSessionServices(services_dir, vars, opts.exec_overrides, specs,
                                             &load_diag)) {
        std::cerr << load_diag << std::endl;
        return 1;
    }

    prism::host::SignalWake signals(true);
    // PAM/systemd can leave an existing sd-pam helper across exec. It ends
    // after its parent exits; waiting for it would deadlock session shutdown.
    const auto existing = prism::session::ListDirectChildren();
    const std::set<pid_t> inherited(existing.begin(), existing.end());
    if (::prctl(PR_SET_CHILD_SUBREAPER, 1) != 0) {
        return 1;
    }

    std::map<std::string, prism::session::ChannelPair> channels;
    if (!prism::session::CreateChannels(specs, channels)) {
        prism::session::CloseAllChannels(channels);
        return 1;
    }

    std::vector<prism::session::ManagedService> managed;
    managed.reserve(specs.size());

    std::string launch_diag;
    int result = 0;
    if (!prism::session::LaunchAllTiers(specs, channels, signals, managed, &launch_diag)) {
        if (!launch_diag.empty()) {
            std::cerr << launch_diag << std::endl;
        }
        result = 1;
    }

    prism::session::CloseAllChannels(channels);

    if (result == 0) {
        std::cout << "session";
        for (const auto &svc : managed) {
            std::cout << ' ' << svc.spec.id << '=' << svc.pid;
        }
        std::cout << std::endl;

        result = prism::session::RunSessionLoop(managed, signals);
    }

    const int shutdown_result =
        prism::session::ShutdownManagedServices(managed, inherited, signals);
    return (result != 0) ? result : shutdown_result;
}
