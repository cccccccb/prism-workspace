#include "session_orchestrator_p.hpp"

#include "prism/session/readiness.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <spawn.h>
#include <stdexcept>
#include <string_view>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

extern char **environ;

namespace prism::session {

namespace {

constexpr std::uint64_t kTierShutdownTimeoutNs = 1500000000ULL;
constexpr std::uint64_t kFinalSweepTimeoutNs = 2000000000ULL;
constexpr std::size_t kMaxReadyBufferBytes = 64U;

struct PendingReadiness {
    std::size_t managed_index{0};
    int read_fd{-1};
    std::uint64_t deadline_ns{0};
    std::string buffer;
    bool done{false};
    bool ok{false};

    void CloseFd() noexcept
    {
        if (read_fd >= 0) {
            ::close(read_fd);
            read_fd = -1;
        }
    }
};

std::uint64_t NowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::vector<std::string> BuildEnvWithReadyFd(int ready_target_fd)
{
    const std::string prefix = std::string(kReadyFdEnvVar) + "=";
    std::vector<std::string> storage;
    if (environ) {
        for (char **entry = environ; *entry != nullptr; ++entry) {
            const std::string_view item(*entry);
            if (!item.starts_with(prefix)) {
                storage.emplace_back(item);
            }
        }
    }
    storage.push_back(prefix + std::to_string(ready_target_fd));
    return storage;
}

bool DuplicateAboveTargets(int &source_fd, int min_safe_fd, int target_a, int target_b,
                           std::vector<int> &temp_fds) noexcept
{
    if (source_fd != target_a && source_fd != target_b) {
        return true;
    }

    const int dup_fd = ::fcntl(source_fd, F_DUPFD_CLOEXEC, min_safe_fd);
    if (dup_fd < 0) {
        return false;
    }
    temp_fds.push_back(dup_fd);
    source_fd = dup_fd;
    return true;
}

void CloseFdList(const std::vector<int> &fds) noexcept
{
    for (int fd : fds) {
        if (fd >= 0) {
            ::close(fd);
        }
    }
}

pid_t SpawnManagedService(const SessionServiceSpec &spec,
                          const std::map<std::string, ChannelPair> &channels,
                          int *out_ready_read_fd, std::string *diagnostic)
{
    if (out_ready_read_fd) {
        *out_ready_read_fd = -1;
    }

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

    int channel_source_fd = -1;
    int channel_target_fd = -1;
    if (spec.channel.has_value()) {
        const auto ch_it = channels.find(spec.channel->name);
        if (ch_it == channels.end()) {
            if (diagnostic) {
                *diagnostic = "Missing IPC channel '" + spec.channel->name + "' for service '" +
                              spec.id + "'";
            }
            return 0;
        }
        channel_source_fd = (spec.channel->endpoint == ChannelEndpoint::EndpointA)
                                ? ch_it->second.fds[0]
                                : ch_it->second.fds[1];
        channel_target_fd = spec.channel->target_fd;
    }

    int ready_pipe[2]{-1, -1};
    int ready_source_fd = -1;
    int ready_target_fd = -1;
    if (spec.readiness == ReadinessMode::Notify) {
        if (::pipe2(ready_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
            if (diagnostic) {
                *diagnostic = "Failed creating readiness pipe for service '" + spec.id + "'";
            }
            return 0;
        }
        ready_source_fd = ready_pipe[1];
        ready_target_fd = (channel_target_fd == 4) ? 5 : 4;
    }

    const int min_safe_fd = std::max(channel_target_fd, ready_target_fd) + 1;
    std::vector<int> temp_fds;
    bool dup_ok = true;
    if (channel_source_fd >= 0) {
        dup_ok = DuplicateAboveTargets(channel_source_fd, min_safe_fd, channel_target_fd,
                                       ready_target_fd, temp_fds);
    }
    if (dup_ok && ready_source_fd >= 0) {
        dup_ok = DuplicateAboveTargets(ready_source_fd, min_safe_fd, channel_target_fd,
                                       ready_target_fd, temp_fds);
    }
    if (!dup_ok) {
        CloseFdList(temp_fds);
        CloseFdList({ready_pipe[0], ready_pipe[1]});
        if (diagnostic) {
            *diagnostic = "Failed preparing child descriptors for service '" + spec.id + "'";
        }
        return 0;
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    if (channel_source_fd >= 0) {
        posix_spawn_file_actions_adddup2(&actions, channel_source_fd, channel_target_fd);
    }
    if (ready_source_fd >= 0) {
        posix_spawn_file_actions_adddup2(&actions, ready_source_fd, ready_target_fd);
    }

    std::vector<std::string> env_storage;
    std::vector<char *> env_ptrs;
    char **child_env = environ;
    if (ready_target_fd >= 0) {
        env_storage = BuildEnvWithReadyFd(ready_target_fd);
        env_ptrs.reserve(env_storage.size() + 1U);
        for (auto &entry : env_storage) {
            env_ptrs.push_back(entry.data());
        }
        env_ptrs.push_back(nullptr);
        child_env = env_ptrs.data();
    }

    pid_t pid{};
    const int error =
        ::posix_spawn(&pid, spec.executable.c_str(), &actions, nullptr, words.data(), child_env);
    posix_spawn_file_actions_destroy(&actions);
    CloseFdList(temp_fds);
    if (ready_pipe[1] >= 0) {
        ::close(ready_pipe[1]);
    }

    if (error != 0) {
        if (ready_pipe[0] >= 0) {
            ::close(ready_pipe[0]);
        }
        if (diagnostic) {
            *diagnostic = "Session spawn failed for '" + spec.id + "' (" +
                          spec.executable.string() + ") error=" + std::to_string(error);
        }
        return 0;
    }

    if (out_ready_read_fd) {
        *out_ready_read_fd = ready_pipe[0];
    } else if (ready_pipe[0] >= 0) {
        ::close(ready_pipe[0]);
    }
    return pid;
}

bool DependenciesSatisfied(const SessionServiceSpec &spec, const std::set<std::string> &ready_ids,
                           std::string *missing_dep)
{
    for (const auto &dep_id : spec.depends_on) {
        if (!ready_ids.contains(dep_id)) {
            if (missing_dep) {
                *missing_dep = dep_id;
            }
            return false;
        }
    }
    return true;
}

template <typename OnExit>
void ReapExitedServices(std::vector<ManagedService> &managed, OnExit &&on_exit)
{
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
        on_exit(svc);
    }
}

void ClosePendingReadiness(std::vector<PendingReadiness> &pending) noexcept
{
    for (auto &item : pending) {
        item.CloseFd();
    }
}

bool HandleReadinessPipeEvent(PendingReadiness &item, ManagedService &svc,
                              std::set<std::string> &ready_ids, std::string *diagnostic)
{
    char chunk[64]{};
    for (;;) {
        const ssize_t n = ::read(item.read_fd, chunk, sizeof(chunk));
        if (n > 0) {
            if (item.buffer.size() < kMaxReadyBufferBytes) {
                const std::size_t take = std::min(static_cast<std::size_t>(n),
                                                  kMaxReadyBufferBytes - item.buffer.size());
                item.buffer.append(chunk, take);
            }
            if (item.buffer.find(kReadyToken) != std::string::npos) {
                item.CloseFd();
                item.done = true;
                item.ok = true;
                ready_ids.insert(svc.spec.id);
                return true;
            }
            continue;
        }

        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return true;
        }

        item.CloseFd();
        item.done = true;
        if (item.buffer.find("READY") != std::string::npos) {
            item.ok = true;
            ready_ids.insert(svc.spec.id);
            return true;
        }

        item.ok = false;
        if (diagnostic) {
            *diagnostic = "Service '" + svc.spec.id + "' closed readiness channel before READY";
        }
        return false;
    }
}

bool WaitForTierReadiness(std::vector<PendingReadiness> &pending,
                          std::vector<ManagedService> &managed, prism::host::SignalWake &signals,
                          std::set<std::string> &ready_ids, std::string *diagnostic)
{
    const auto &stopping = signals.Stopping();

    for (;;) {
        if (stopping) {
            ClosePendingReadiness(pending);
            if (diagnostic) {
                *diagnostic = "Session interrupted while waiting for tier readiness";
            }
            return false;
        }

        const std::uint64_t now = NowNs();
        std::optional<std::uint64_t> earliest_deadline;
        std::vector<pollfd> poll_fds;
        std::vector<std::size_t> poll_map;
        poll_fds.push_back(pollfd{signals.Fd(), POLLIN, 0});

        for (std::size_t idx = 0; idx < pending.size(); ++idx) {
            auto &item = pending[idx];
            if (item.done) {
                continue;
            }

            if (now >= item.deadline_ns) {
                item.CloseFd();
                item.done = true;
                item.ok = false;

                auto &svc = managed[item.managed_index];
                const std::string msg = "Service '" + svc.spec.id +
                                        "' timed out waiting for readiness (" +
                                        std::to_string(svc.spec.ready_timeout_ms) + "ms)";
                if (svc.spec.role == ServiceRole::Critical) {
                    ClosePendingReadiness(pending);
                    if (diagnostic) {
                        *diagnostic = msg;
                    }
                    return false;
                }

                std::cerr << msg << std::endl;
                if (svc.pid > 0) {
                    ::kill(svc.pid, SIGTERM);
                }
                continue;
            }

            if (!earliest_deadline || item.deadline_ns < *earliest_deadline) {
                earliest_deadline = item.deadline_ns;
            }
            poll_fds.push_back(pollfd{item.read_fd, POLLIN, 0});
            poll_map.push_back(idx);
        }

        if (poll_map.empty()) {
            return true;
        }

        const int timeout_ms = prism::host::Timeout(now, earliest_deadline);
        const int waited = ::poll(poll_fds.data(), poll_fds.size(), timeout_ms);
        if (waited < 0 && errno != EINTR) {
            ClosePendingReadiness(pending);
            if (diagnostic) {
                *diagnostic = "poll() failed while waiting for tier readiness";
            }
            return false;
        }

        if (poll_fds[0].revents != 0) {
            signals.Consume();
        }

        for (std::size_t i = 0; i < poll_map.size(); ++i) {
            if (poll_fds[i + 1U].revents == 0) {
                continue;
            }

            auto &item = pending[poll_map[i]];
            auto &svc = managed[item.managed_index];
            std::string item_diag;
            if (!HandleReadinessPipeEvent(item, svc, ready_ids, &item_diag)) {
                if (svc.spec.role == ServiceRole::Critical) {
                    ClosePendingReadiness(pending);
                    if (diagnostic) {
                        *diagnostic = std::move(item_diag);
                    }
                    return false;
                }
                std::cerr << item_diag << std::endl;
            }
        }

        bool critical_exited = false;
        ReapExitedServices(managed, [&](ManagedService &exited) {
            ready_ids.erase(exited.spec.id);
            if (exited.spec.role == ServiceRole::Critical) {
                critical_exited = true;
                if (diagnostic && diagnostic->empty()) {
                    *diagnostic = "Critical service '" + exited.spec.id + "' exited during startup";
                }
            }
        });
        if (critical_exited) {
            ClosePendingReadiness(pending);
            return false;
        }
    }
}

void ShutdownTier(ServiceTier tier, std::vector<ManagedService> &managed,
                  prism::host::SignalWake &signals)
{
    bool any_live = false;
    for (auto &svc : managed) {
        if (svc.spec.tier == tier && svc.pid > 0) {
            ::kill(svc.pid, SIGTERM);
            any_live = true;
        }
    }
    if (!any_live) {
        return;
    }

    const std::uint64_t deadline = prism::host::After(NowNs(), kTierShutdownTimeoutNs);
    bool escalated = false;

    for (;;) {
        bool remaining = false;
        for (auto &svc : managed) {
            if (svc.spec.tier != tier || svc.pid <= 0) {
                continue;
            }

            int status{};
            const pid_t reaped = ::waitpid(svc.pid, &status, WNOHANG);
            if (reaped == svc.pid || (reaped < 0 && errno != EINTR)) {
                svc.pid = 0;
                continue;
            }

            remaining = true;
            if (!escalated && NowNs() >= deadline) {
                ::kill(svc.pid, SIGKILL);
            }
        }

        if (!remaining) {
            break;
        }

        escalated |= NowNs() >= deadline;
        pollfd wake{signals.Fd(), POLLIN, 0};
        const int timeout_ms =
            prism::host::Timeout(NowNs(), escalated ? std::nullopt : std::optional{deadline});
        const int waited = ::poll(&wake, 1, timeout_ms);
        if (waited < 0 && errno != EINTR) {
            break;
        }
        if (wake.revents != 0) {
            signals.Consume();
        }
    }
}

} // namespace

void ChannelPair::CloseAll() noexcept
{
    for (int &fd : fds) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
}

std::vector<pid_t> ListDirectChildren()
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

bool CreateChannels(const std::vector<SessionServiceSpec> &specs,
                    std::map<std::string, ChannelPair> &out_channels)
{
    for (const auto &spec : specs) {
        if (!spec.channel.has_value() || out_channels.contains(spec.channel->name)) {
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

bool LaunchAllTiers(const std::vector<SessionServiceSpec> &specs,
                    const std::map<std::string, ChannelPair> &channels,
                    prism::host::SignalWake &signals, std::vector<ManagedService> &managed,
                    std::string *diagnostic)
{
    std::set<std::string> ready_ids;

    for (const auto tier : kStartupTierOrder) {
        std::vector<PendingReadiness> tier_pending;

        for (const auto &spec : specs) {
            if (spec.tier != tier) {
                continue;
            }

            if (spec.optional && !std::filesystem::exists(spec.executable)) {
                continue;
            }

            std::string missing_dep;
            if (!DependenciesSatisfied(spec, ready_ids, &missing_dep)) {
                const std::string msg = "Skipping service '" + spec.id + "' (tier '" +
                                        std::string(ServiceTierName(tier)) + "'): dependency '" +
                                        missing_dep + "' is not ready";
                if (spec.role == ServiceRole::Critical) {
                    ClosePendingReadiness(tier_pending);
                    if (diagnostic) {
                        *diagnostic = msg;
                    }
                    return false;
                }
                std::cerr << msg << std::endl;
                continue;
            }

            int ready_read_fd = -1;
            std::string spawn_diag;
            const pid_t pid = SpawnManagedService(spec, channels, &ready_read_fd, &spawn_diag);
            if (pid == 0) {
                if (spec.role == ServiceRole::Critical) {
                    ClosePendingReadiness(tier_pending);
                    if (diagnostic) {
                        *diagnostic = std::move(spawn_diag);
                    }
                    return false;
                }
                std::cerr << spawn_diag << std::endl;
                continue;
            }

            const std::size_t managed_index = managed.size();
            managed.push_back({spec, pid});

            if (spec.readiness == ReadinessMode::Notify && ready_read_fd >= 0) {
                const std::uint64_t timeout_ns =
                    static_cast<std::uint64_t>(spec.ready_timeout_ms) * 1000000ULL;
                tier_pending.push_back(PendingReadiness{managed_index,
                                                        ready_read_fd,
                                                        prism::host::After(NowNs(), timeout_ns),
                                                        {},
                                                        false,
                                                        false});
            } else {
                ready_ids.insert(spec.id);
            }
        }

        if (!tier_pending.empty()) {
            if (!WaitForTierReadiness(tier_pending, managed, signals, ready_ids, diagnostic)) {
                return false;
            }
        }
    }

    return true;
}

int RunSessionLoop(std::vector<ManagedService> &managed, prism::host::SignalWake &signals)
{
    int result = 0;
    const auto &stopping = signals.Stopping();

    while (!stopping) {
        ReapExitedServices(managed, [&](ManagedService &exited) {
            if (exited.spec.role == ServiceRole::Critical) {
                result = 1;
                signals.RequestStop();
            }
        });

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

    return result;
}

int ShutdownManagedServices(std::vector<ManagedService> &managed, const std::set<pid_t> &inherited,
                            prism::host::SignalWake &signals)
{
    int result = 0;

    for (auto it = kStartupTierOrder.rbegin(); it != kStartupTierOrder.rend(); ++it) {
        ShutdownTier(*it, managed, signals);
    }

    const std::uint64_t sweep_deadline = prism::host::After(NowNs(), kFinalSweepTimeoutNs);
    bool escalated = false;

    for (;;) {
        bool remaining = false;
        bool rescan = false;
        for (const auto child : ListDirectChildren()) {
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
                if (NowNs() >= sweep_deadline) {
                    ::kill(child, SIGKILL);
                }
            } else if (errno != ECHILD && errno != EINTR) {
                result = 1;
            } else if (errno != EINTR) {
                rescan = true;
            }
        }

        if (!remaining) {
            break;
        }
        if (rescan) {
            continue;
        }

        escalated |= NowNs() >= sweep_deadline;
        pollfd wake{signals.Fd(), POLLIN, 0};
        const int timeout_ms =
            prism::host::Timeout(NowNs(), escalated ? std::nullopt : std::optional{sweep_deadline});
        const int waited = ::poll(&wake, 1, timeout_ms);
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

} // namespace prism::session
