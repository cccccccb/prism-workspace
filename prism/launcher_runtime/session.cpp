#include "session_manifest_p.hpp"

#include "prism/host/event_wait.hpp"
#include "prism/wm/render_policy.hpp"

#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <poll.h>
#include <set>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

extern char **environ;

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
constexpr std::uint64_t kShutdownTimeoutNs = 3000000000ULL;

struct ManagedService {
    prism::session::SessionServiceSpec spec;
    pid_t pid{0};
};

struct ChannelPair {
    int fds[2]{-1, -1};

    void CloseAll() noexcept
    {
        for (int &fd : fds) {
            if (fd >= 0) {
                ::close(fd);
                fd = -1;
            }
        }
    }
};

std::uint64_t Now()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::vector<pid_t> Children()
{
    const auto pid = std::to_string(::getpid());
    std::ifstream input("/proc/self/task/" + pid + "/children");
    if (!input) {
        throw std::runtime_error("Cannot inspect session child ownership");
    }

    std::vector<pid_t> children;
    pid_t child{};
    while (input >> child) {
        children.push_back(child);
    }

    return children;
}

bool CreateChannels(const std::vector<prism::session::SessionServiceSpec> &specs,
                    std::map<std::string, ChannelPair> &out_channels)
{
    for (const auto &spec : specs) {
        if (!spec.channel.has_value()) {
            continue;
        }
        if (out_channels.contains(spec.channel->name)) {
            continue;
        }

        ChannelPair pair;
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair.fds) != 0) {
            return false;
        }
        out_channels.emplace(spec.channel->name, pair);
    }

    return true;
}

void CloseAllChannels(std::map<std::string, ChannelPair> &channels) noexcept
{
    for (auto &[name, pair] : channels) {
        (void)name;
        pair.CloseAll();
    }
    channels.clear();
}

pid_t SpawnManagedService(const prism::session::SessionServiceSpec &spec,
                          const std::map<std::string, ChannelPair> &channels,
                          std::string *diagnostic)
{
    std::vector<std::string> argv_storage;
    argv_storage.reserve(spec.args.size() + 1U);
    argv_storage.push_back(spec.executable.string());
    for (const auto &arg : spec.args) {
        argv_storage.push_back(arg);
    }

    std::vector<char *> words;
    words.reserve(argv_storage.size() + 1U);
    for (auto &word : argv_storage) {
        words.push_back(word.data());
    }
    words.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);

    int temp_dup_fd = -1;
    if (spec.channel.has_value()) {
        const auto ch_it = channels.find(spec.channel->name);
        if (ch_it == channels.end()) {
            posix_spawn_file_actions_destroy(&actions);
            if (diagnostic) {
                *diagnostic = "Missing IPC channel '" + spec.channel->name + "' for service '" +
                              spec.id + "'";
            }
            return 0;
        }

        const int endpoint_fd =
            (spec.channel->endpoint == prism::session::ChannelEndpoint::EndpointA)
                ? ch_it->second.fds[0]
                : ch_it->second.fds[1];
        const int target_fd = spec.channel->target_fd;

        int source_fd = endpoint_fd;
        if (source_fd == target_fd) {
            temp_dup_fd = ::fcntl(endpoint_fd, F_DUPFD_CLOEXEC, target_fd + 1);
            if (temp_dup_fd < 0) {
                posix_spawn_file_actions_destroy(&actions);
                if (diagnostic) {
                    *diagnostic = "Failed duplicating endpoint fd for service '" + spec.id + "'";
                }
                return 0;
            }
            source_fd = temp_dup_fd;
        }

        posix_spawn_file_actions_adddup2(&actions, source_fd, target_fd);
    }

    pid_t pid{};
    const int error =
        ::posix_spawn(&pid, spec.executable.c_str(), &actions, nullptr, words.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (temp_dup_fd >= 0) {
        ::close(temp_dup_fd);
    }

    if (error != 0) {
        if (diagnostic) {
            *diagnostic = "Session spawn failed for '" + spec.id + "' (" +
                          spec.executable.string() + ") error=" + std::to_string(error);
        }
        return 0;
    }

    return pid;
}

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

} // namespace

int main(int argc, char **argv)
{
    const auto bin = std::filesystem::canonical("/proc/self/exe").parent_path();
    const auto share = bin.parent_path() / "share/prism";
    std::filesystem::path apps_root = share / "apps";
    std::filesystem::path themes_root = share / "themes";
    std::filesystem::path explicit_services_dir;
    std::string theme_id(kDefaultTheme);
    std::string color_scheme(kDefaultColorScheme);
    prism::wm::ScanoutPolicy scanout = prism::wm::ScanoutPolicy::Auto;
    bool scanout_seen = false;
    std::map<std::string, std::filesystem::path> exec_overrides;

    for (int i = 1; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (++i >= argc) {
            return 2;
        }

        if (option == kOptWm) {
            exec_overrides[std::string(kServiceIdWm)] = argv[i];
        } else if (option == kOptLauncher) {
            exec_overrides[std::string(kServiceIdLauncher)] = argv[i];
        } else if (option == kOptAppsRoot) {
            apps_root = argv[i];
        } else if (option == kOptThemesRoot) {
            themes_root = argv[i];
        } else if (option == kOptTheme) {
            theme_id = argv[i];
        } else if (option == kOptColorScheme) {
            color_scheme = argv[i];
        } else if (option == kOptServicesDir) {
            explicit_services_dir = argv[i];
        } else if (option == kOptOverrideExec) {
            std::string svc_id;
            std::filesystem::path svc_exec;
            if (!ParseOverrideArg(argv[i], svc_id, svc_exec)) {
                return 2;
            }
            exec_overrides[std::move(svc_id)] = std::move(svc_exec);
        } else if (option == kOptScanout) {
            const auto policy = prism::wm::ParseScanoutPolicy(argv[i]);
            if (scanout_seen || !policy) {
                return 2;
            }
            scanout = *policy;
            scanout_seen = true;
        } else {
            return 2;
        }
    }

    const prism::session::SessionVariables vars{
        bin.string(),
        share.string(),
        apps_root.string(),
        themes_root.string(),
        theme_id,
        color_scheme,
        std::string(prism::wm::ScanoutPolicyName(scanout)),
        std::to_string(::getpid()),
        std::string(kDefaultWaylandDisplay),
    };

    const auto services_dir = prism::session::ResolveServicesDirectory(bin, explicit_services_dir);
    std::vector<prism::session::SessionServiceSpec> specs;
    std::string load_diag;
    if (!prism::session::LoadSessionServices(services_dir, vars, exec_overrides, specs,
                                             &load_diag)) {
        std::cerr << load_diag << std::endl;
        return 1;
    }

    prism::host::SignalWake signals(true);
    const auto &stopping = signals.Stopping();
    // PAM/systemd can leave an existing sd-pam helper across exec. It ends
    // after its parent exits; waiting for it would deadlock session shutdown.
    const auto existing = Children();
    const std::set<pid_t> inherited(existing.begin(), existing.end());
    if (::prctl(PR_SET_CHILD_SUBREAPER, 1) != 0) {
        return 1;
    }

    std::map<std::string, ChannelPair> channels;
    if (!CreateChannels(specs, channels)) {
        CloseAllChannels(channels);
        return 1;
    }

    std::vector<ManagedService> managed;
    managed.reserve(specs.size());
    int result = 0;

    for (auto &spec : specs) {
        if (spec.optional && !std::filesystem::exists(spec.executable)) {
            continue;
        }

        std::string spawn_diag;
        const pid_t pid = SpawnManagedService(spec, channels, &spawn_diag);
        if (pid == 0) {
            std::cerr << spawn_diag << std::endl;
            if (spec.role == prism::session::ServiceRole::Critical) {
                signals.RequestStop();
                result = 1;
                break;
            }
            continue;
        }

        managed.push_back({std::move(spec), pid});
    }

    CloseAllChannels(channels);

    if (result == 0) {
        std::cout << "session";
        for (const auto &svc : managed) {
            std::cout << ' ' << svc.spec.id << '=' << svc.pid;
        }
        std::cout << std::endl;
    }

    while (!stopping) {
        for (auto &svc : managed) {
            if (svc.pid == 0) {
                continue;
            }

            int status{};
            const pid_t reaped = ::waitpid(svc.pid, &status, WNOHANG);
            const bool exited = (reaped == svc.pid) || (reaped < 0 && errno != EINTR);
            if (!exited) {
                continue;
            }

            // Ownership ended: never signal a possibly reused PID.
            svc.pid = 0;
            if (svc.spec.role == prism::session::ServiceRole::Critical) {
                result = 1;
                signals.RequestStop();
            }
        }

        if (!stopping) {
            pollfd wake{signals.Fd(), POLLIN, 0};
            const int waited = ::poll(&wake, 1, -1);
            if (waited < 0 && errno != EINTR) {
                result = 1;
                signals.RequestStop();
            }
            if (wake.revents != 0) {
                signals.Consume();
            }
        }
    }

    for (auto it = managed.rbegin(); it != managed.rend(); ++it) {
        if (it->pid > 0) {
            ::kill(it->pid, SIGTERM);
        }
    }

    const auto deadline = prism::host::After(Now(), kShutdownTimeoutNs);
    bool escalated = false;
    for (;;) {
        bool remaining = false;
        bool rescan = false;
        for (const auto child : Children()) {
            if (inherited.contains(child)) {
                continue;
            }

            remaining = true;
            int status{};
            const pid_t reaped = ::waitpid(child, &status, WNOHANG);
            if (reaped == child) {
                rescan = true;
                for (auto &svc : managed) {
                    if (svc.pid == child) {
                        svc.pid = 0;
                    }
                }
            } else if (reaped == 0) {
                remaining = true;
                if (Now() >= deadline) {
                    ::kill(child, SIGKILL);
                }
            } else if (errno != ECHILD && errno != EINTR) {
                result = 1;
            } else if (errno == EINTR) {
                remaining = true;
            } else {
                rescan = true;
            }
        }

        if (!remaining) {
            break;
        }
        if (rescan) {
            continue;
        }

        escalated |= Now() >= deadline;
        pollfd wake{signals.Fd(), POLLIN, 0};
        const int waited =
            ::poll(&wake, 1,
                   prism::host::Timeout(Now(), escalated ? std::nullopt : std::optional{deadline}));
        if (waited < 0 && errno != EINTR) {
            result = 1;
            break;
        }
        if (wake.revents != 0) {
            signals.Consume();
        }
    }

    return result;
}
