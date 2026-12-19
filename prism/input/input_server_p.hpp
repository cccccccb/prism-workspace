#pragma once

#include "input_wayland_p.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace prism::input {

std::filesystem::path ResolveInputSocketPath(const std::filesystem::path &override_path = {});

class InputServer {
public:
    InputServer(std::filesystem::path socket_path, std::string wayland_display);
    ~InputServer();

    InputServer(const InputServer &) = delete;
    InputServer &operator=(const InputServer &) = delete;

    bool Start(std::string *diagnostic = nullptr);
    int Run(const std::atomic<bool> &stop_flag);
    void Stop() noexcept;

private:
    enum class ClientPhase : std::uint8_t {
        Reading,
        PendingClipboardRead,
        Writing,
    };

    struct ClientSlot {
        int fd{-1};
        ClientPhase phase{ClientPhase::Reading};
        std::string read_buf;
        std::string write_buf;
        std::size_t write_offset{0};
        std::uint64_t deadline_ns{0};
        int clip_pipe_fd{-1};
        std::string clip_mime;
        std::string clip_buf;
        std::uint64_t clip_deadline_ns{0};

        bool Active() const noexcept
        {
            return fd >= 0;
        }

        void CloseClipboardPipe() noexcept;
        void Close() noexcept;
    };

    static constexpr std::size_t kMaxClients = 16U;

    ClientSlot *FindFreeSlot() noexcept;
    void AcceptPending(std::uint64_t now_ns);
    void ProcessRead(ClientSlot &slot);
    void ProcessClipboardPipeRead(ClientSlot &slot, std::uint64_t now_ns);
    void ProcessWrite(ClientSlot &slot) noexcept;
    void DispatchRequestLine(ClientSlot &slot, std::string_view raw_line);
    void HandleMcpInvoke(ClientSlot &slot, const nlohmann::json &parsed);
    void HandleMcpOverview(ClientSlot &slot);
    void BeginWriteJson(ClientSlot &slot, const nlohmann::json &payload);
    void CompleteClipboardRead(ClientSlot &slot, bool has_selection, std::string mime,
                               std::string text);

    std::filesystem::path socket_path_;
    WaylandInputDriver driver_;
    int listen_fd_{-1};
    std::array<ClientSlot, kMaxClients> clients_;
};

} // namespace prism::input
