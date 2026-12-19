#pragma once

#include "capture_encode_p.hpp"
#include "capture_wayland_p.hpp"

#include "prism/capture/capture_contract.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace prism::capture {

struct PipelineConfig {
    std::string wayland_display;
    std::filesystem::path output_dir;
    CaptureFormat default_file_format{CaptureFormat::PngFast};
    std::size_t worker_count{2U};
    std::size_t max_retained_files{8U};
    std::uint32_t coalesce_window_ms{16U};
};

struct PendingCaptureJob {
    std::uint64_t client_token{0};
    CaptureRequestDto request;
    CaptureDelivery delivery{CaptureDelivery::File};
    CaptureFormat effective_format{CaptureFormat::PngFast};
    CaptureClock::time_point submitted_at{};
};

struct CompletedCaptureJob {
    std::uint64_t client_token{0};
    CaptureReplyDto reply;
};

struct PipelineStats {
    std::size_t active_workers{0};
    std::size_t retained_limit{0};
    std::uint64_t total_captures{0};
    std::uint64_t coalesced_hits{0};
    bool jpeg_available{false};
};

class CapturePipeline {
public:
    explicit CapturePipeline(PipelineConfig config);
    ~CapturePipeline();

    CapturePipeline(const CapturePipeline &) = delete;
    CapturePipeline &operator=(const CapturePipeline &) = delete;

    bool Start();
    void Stop() noexcept;

    int CompletionEventFd() const noexcept
    {
        return event_fd_;
    }

    bool Submit(PendingCaptureJob job, std::string *diagnostic);
    std::vector<CompletedCaptureJob> DrainCompletions();
    PipelineStats Stats() const noexcept;

private:
    struct EncodeJob {
        PendingCaptureJob pending;
        std::shared_ptr<const CapturedFrame> frame;
        std::uint64_t capture_ms{0};
        bool coalesced{false};
    };

    static constexpr std::size_t kMaxCaptureQueue = 64U;
    static constexpr std::size_t kMaxEncodeQueue = 64U;

    void CaptureThreadMain();
    void EncodeWorkerMain();
    void EnqueueCompletion(std::uint64_t client_token, CaptureReplyDto reply);
    void SignalCompletionFd() noexcept;
    bool CanReuseRecentFrame(const PendingCaptureJob &job,
                             std::shared_ptr<const CapturedFrame> &out_frame) const;

    PipelineConfig config_;
    int event_fd_{-1};

    mutable std::mutex capture_mu_;
    std::condition_variable capture_cv_;
    std::deque<PendingCaptureJob> capture_queue_;

    mutable std::mutex encode_mu_;
    std::condition_variable encode_cv_;
    std::deque<EncodeJob> encode_queue_;

    mutable std::mutex completion_mu_;
    std::vector<CompletedCaptureJob> completions_;

    mutable std::mutex cache_mu_;
    std::shared_ptr<const CapturedFrame> last_frame_;

    std::mutex prune_mu_;

    std::atomic<bool> stopping_{false};
    std::atomic<std::uint64_t> total_captures_{0};
    std::atomic<std::uint64_t> coalesced_hits_{0};

    std::thread capture_thread_;
    std::vector<std::thread> encode_workers_;
};

} // namespace prism::capture
