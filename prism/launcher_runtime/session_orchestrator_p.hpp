#pragma once

#include "session_manifest_p.hpp"

#include "prism/host/event_wait.hpp"

#include <map>
#include <set>
#include <string>
#include <sys/types.h>
#include <vector>

namespace prism::session {

struct ManagedService {
    SessionServiceSpec spec;
    pid_t pid{0};
};

struct ChannelPair {
    int fds[2]{-1, -1};

    void CloseAll() noexcept;
};

std::vector<pid_t> ListDirectChildren();

bool CreateChannels(const std::vector<SessionServiceSpec> &specs,
                    std::map<std::string, ChannelPair> &out_channels);

void CloseAllChannels(std::map<std::string, ChannelPair> &channels) noexcept;

bool LaunchAllTiers(const std::vector<SessionServiceSpec> &specs,
                    const std::map<std::string, ChannelPair> &channels,
                    prism::host::SignalWake &signals, std::vector<ManagedService> &managed,
                    std::string *diagnostic);

int RunSessionLoop(std::vector<ManagedService> &managed, prism::host::SignalWake &signals);

int ShutdownManagedServices(std::vector<ManagedService> &managed, const std::set<pid_t> &inherited,
                            prism::host::SignalWake &signals);

} // namespace prism::session
