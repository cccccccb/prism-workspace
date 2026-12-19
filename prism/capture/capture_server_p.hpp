#pragma once

#include "capture_pipeline_p.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace prism::capture {

class CaptureServer {
public:
    CaptureServer(std::filesystem::path socket_path, PipelineConfig pipeline_config);
    ~CaptureServer();

    CaptureServer(const CaptureServer &) = delete;
    CaptureServer &operator=(const CaptureServer &) = delete;

    bool Start(std::string *diagnostic = nullptr);
    int Run(const std::atomic<bool> &stop_flag);
    void Stop() noexcept;

private:
    enum class ClientPhase : std::uint8_t {
        Reading,
        PendingEncode,
        Writing,
    };

    struct ClientSlot {
        int fd{-1};
        std::uint64_t token{0};
        ClientPhase phase{ClientPhase::Reading};
        bool mcp_mode{false};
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

    static constexpr std::size_t kMaxClients = 16U;

    ClientSlot *FindFreeSlot() noexcept;
    ClientSlot *FindByToken(std::uint64_t token) noexcept;
    void AcceptPending(std::uint64_t now_ns);
    void ProcessRead(ClientSlot &slot);
    void ProcessWrite(ClientSlot &slot) noexcept;
    void DispatchRequestLine(ClientSlot &slot, std::string_view raw_line);
    void DispatchMcpInvoke(ClientSlot &slot, const nlohmann::json &parsed);
    void DispatchMcpOverview(ClientSlot &slot);
    void BeginWriteReply(ClientSlot &slot, const CaptureReplyDto &reply);
    void BeginWriteJson(ClientSlot &slot, const nlohmann::json &payload);
    void DrainCompletions();

    std::filesystem::path socket_path_;
    PipelineConfig pipeline_config_;
    CapturePipeline pipeline_;
    int listen_fd_{-1};
    std::uint64_t next_token_{1};
    std::array<ClientSlot, kMaxClients> clients_;
};

} // namespace prism::capture
