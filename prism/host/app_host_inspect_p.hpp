#pragma once

#include "app_host_lumen_p.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <poll.h>
#include <span>
#include <string>
#include <vector>

namespace prism::sdk {

class ModuleSession;

class AppHostInspectServer {
public:
    static constexpr std::size_t kMaxActiveClients = 4U;

    AppHostInspectServer() = default;
    ~AppHostInspectServer();

    AppHostInspectServer(const AppHostInspectServer &) = delete;
    AppHostInspectServer &operator=(const AppHostInspectServer &) = delete;

    bool Start(std::uint64_t instance_id, std::string app_id);
    void Stop() noexcept;

    bool Active() const noexcept
    {
        return listen_fd_ >= 0;
    }

    std::size_t AppendPollFds(std::vector<pollfd> &fds) const;
    int TimeoutMs(std::uint64_t now_ns, int current_timeout_ms) const noexcept;

    void Pump(std::uint64_t now_ns, std::span<const pollfd> poll_fds, std::size_t fd_offset,
              AppHostLumenController &lumen, ModuleSession *business, bool host_healthy);

private:
    enum class ClientPhase : std::uint8_t {
        Reading,
        Writing,
    };

    struct ClientSlot {
        int fd{-1};
        ClientPhase phase{ClientPhase::Reading};
        std::string read_buf;
        std::string write_buf;
        std::size_t write_offset{0};
        std::uint64_t deadline_ns{0};

        bool Active() const noexcept
        {
            return fd >= 0;
        }

        void Close() noexcept;
    };

    void AcceptPending(std::uint64_t now_ns);
    ClientSlot *FindFreeSlot() noexcept;
    void ProcessRead(ClientSlot &slot, AppHostLumenController &lumen, ModuleSession *business,
                     bool host_healthy);
    void ProcessWrite(ClientSlot &slot) noexcept;
    std::string ExecuteRequestLine(std::string_view raw_line, AppHostLumenController &lumen,
                                   ModuleSession *business, bool host_healthy);

    int listen_fd_{-1};
    std::uint64_t instance_id_{0};
    std::string app_id_;
    std::filesystem::path socket_path_;
    std::array<ClientSlot, kMaxActiveClients> clients_;
};

} // namespace prism::sdk
