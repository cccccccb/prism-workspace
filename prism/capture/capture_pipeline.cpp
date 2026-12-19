#include "capture_pipeline_p.hpp"

#include <algorithm>
#include <cerrno>
#include <sys/eventfd.h>
#include <unistd.h>
#include <utility>

namespace prism::capture {

namespace {

static bool MatchesCaptureKey(const PendingCaptureJob &a, const PendingCaptureJob &b) noexcept
{
    return a.request.output == b.request.output &&
           a.request.overlay_cursor == b.request.overlay_cursor;
}

static CaptureReplyDto MakePipelineError(std::string message, CaptureClock::time_point submitted_at)
{
    CaptureReplyDto reply;
    reply.ok = false;
    reply.error = std::move(message);
    reply.total_ms = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(CaptureClock::now() - submitted_at)
            .count());
    reply.jpeg_available = IsJpegEncoderAvailable();
    return reply;
}

} // namespace

CapturePipeline::CapturePipeline(PipelineConfig config) : config_(std::move(config))
{
    if (config_.output_dir.empty()) {
        config_.output_dir = ResolveCaptureOutputDir();
    }
    if (config_.worker_count == 0) {
        config_.worker_count = 2U;
    }
    config_.worker_count = std::clamp<std::size_t>(config_.worker_count, 1U, 4U);
}

CapturePipeline::~CapturePipeline()
{
    Stop();
}

bool CapturePipeline::Start()
{
    if (event_fd_ >= 0) {
        return true;
    }

    event_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (event_fd_ < 0) {
        return false;
    }

    stopping_.store(false, std::memory_order_release);
    capture_thread_ = std::thread(&CapturePipeline::CaptureThreadMain, this);
    encode_workers_.reserve(config_.worker_count);
    for (std::size_t i = 0; i < config_.worker_count; ++i) {
        encode_workers_.emplace_back(&CapturePipeline::EncodeWorkerMain, this);
    }

    return true;
}

void CapturePipeline::Stop() noexcept
{
    stopping_.store(true, std::memory_order_release);
    capture_cv_.notify_all();
    encode_cv_.notify_all();

    if (capture_thread_.joinable()) {
        capture_thread_.join();
    }

    for (auto &worker : encode_workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    encode_workers_.clear();

    {
        std::lock_guard<std::mutex> lock(cache_mu_);
        last_frame_.reset();
    }

    if (event_fd_ >= 0) {
        ::close(event_fd_);
        event_fd_ = -1;
    }
}

bool CapturePipeline::Submit(PendingCaptureJob job, std::string *diagnostic)
{
    if (stopping_.load(std::memory_order_acquire)) {
        if (diagnostic) {
            *diagnostic = "Capture service is shutting down";
        }
        return false;
    }

    std::shared_ptr<const CapturedFrame> reused;
    if (CanReuseRecentFrame(job, reused)) {
        coalesced_hits_.fetch_add(1U, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(encode_mu_);
            if (encode_queue_.size() >= kMaxEncodeQueue) {
                if (diagnostic) {
                    *diagnostic = "Capture encode queue is saturated";
                }
                return false;
            }
            encode_queue_.push_back({std::move(job), std::move(reused), 0U, true});
        }
        encode_cv_.notify_one();
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(capture_mu_);
        if (capture_queue_.size() >= kMaxCaptureQueue) {
            if (diagnostic) {
                *diagnostic = "Capture request queue is saturated";
            }
            return false;
        }
        capture_queue_.push_back(std::move(job));
    }
    capture_cv_.notify_one();
    return true;
}

std::vector<CompletedCaptureJob> CapturePipeline::DrainCompletions()
{
    if (event_fd_ >= 0) {
        std::uint64_t val = 0;
        while (::read(event_fd_, &val, sizeof(val)) > 0) {
        }
    }

    std::vector<CompletedCaptureJob> out;
    {
        std::lock_guard<std::mutex> lock(completion_mu_);
        out.swap(completions_);
    }
    return out;
}

PipelineStats CapturePipeline::Stats() const noexcept
{
    PipelineStats stats;
    stats.active_workers = config_.worker_count;
    stats.retained_limit = config_.max_retained_files;
    stats.total_captures = total_captures_.load(std::memory_order_relaxed);
    stats.coalesced_hits = coalesced_hits_.load(std::memory_order_relaxed);
    stats.jpeg_available = IsJpegEncoderAvailable();
    return stats;
}

bool CapturePipeline::CanReuseRecentFrame(const PendingCaptureJob &job,
                                          std::shared_ptr<const CapturedFrame> &out_frame) const
{
    if (config_.coalesce_window_ms == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(cache_mu_);
    if (!last_frame_ || !last_frame_->Data()) {
        return false;
    }

    if (last_frame_->overlay_cursor != job.request.overlay_cursor) {
        return false;
    }

    if (!job.request.output.empty() && last_frame_->output_name != job.request.output) {
        return false;
    }

    const auto age_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            CaptureClock::now() - last_frame_->captured_at)
                            .count();
    if (age_ms < 0 || static_cast<std::uint32_t>(age_ms) > config_.coalesce_window_ms) {
        return false;
    }

    out_frame = last_frame_;
    return true;
}

void CapturePipeline::SignalCompletionFd() noexcept
{
    if (event_fd_ < 0) {
        return;
    }

    const std::uint64_t one = 1U;
    (void)::write(event_fd_, &one, sizeof(one));
}

void CapturePipeline::EnqueueCompletion(std::uint64_t client_token, CaptureReplyDto reply)
{
    {
        std::lock_guard<std::mutex> lock(completion_mu_);
        completions_.push_back({client_token, std::move(reply)});
    }
    SignalCompletionFd();
}

void CapturePipeline::CaptureThreadMain()
{
    WaylandCaptureDriver driver(config_.wayland_display);

    while (true) {
        std::vector<PendingCaptureJob> batch;
        {
            std::unique_lock<std::mutex> lock(capture_mu_);
            while (!stopping_.load(std::memory_order_acquire) && capture_queue_.empty()) {
                capture_cv_.wait(lock);
            }

            if (stopping_.load(std::memory_order_acquire)) {
                break;
            }

            PendingCaptureJob lead = std::move(capture_queue_.front());
            capture_queue_.pop_front();
            batch.push_back(std::move(lead));

            // Coalesce all already-queued requests targeting the same output & cursor mode.
            std::deque<PendingCaptureJob> remaining;
            while (!capture_queue_.empty()) {
                PendingCaptureJob next = std::move(capture_queue_.front());
                capture_queue_.pop_front();
                if (MatchesCaptureKey(batch.front(), next)) {
                    batch.push_back(std::move(next));
                } else {
                    remaining.push_back(std::move(next));
                }
            }
            capture_queue_.swap(remaining);
        }

        // Check once more if a freshly cached frame satisfies this batch.
        std::shared_ptr<const CapturedFrame> frame;
        std::uint64_t capture_ms = 0;
        bool batch_coalesced = false;
        std::string diag;

        if (CanReuseRecentFrame(batch.front(), frame)) {
            batch_coalesced = true;
        } else {
            frame = driver.Capture(batch.front().request.output,
                                   batch.front().request.overlay_cursor, capture_ms, &diag);
            if (frame) {
                total_captures_.fetch_add(1U, std::memory_order_relaxed);
                std::lock_guard<std::mutex> cache_lock(cache_mu_);
                last_frame_ = frame;
            }
        }

        // Also coalesce any new matching requests that arrived while Wayland capture ran!
        if (frame) {
            std::lock_guard<std::mutex> lock(capture_mu_);
            std::deque<PendingCaptureJob> remaining;
            while (!capture_queue_.empty()) {
                PendingCaptureJob next = std::move(capture_queue_.front());
                capture_queue_.pop_front();
                if (MatchesCaptureKey(batch.front(), next)) {
                    batch.push_back(std::move(next));
                } else {
                    remaining.push_back(std::move(next));
                }
            }
            capture_queue_.swap(remaining);
        }

        if (!frame) {
            for (const auto &item : batch) {
                EnqueueCompletion(item.client_token, MakePipelineError(diag, item.submitted_at));
            }
            continue;
        }

        if (batch_coalesced) {
            coalesced_hits_.fetch_add(batch.size(), std::memory_order_relaxed);
        } else if (batch.size() > 1U) {
            coalesced_hits_.fetch_add(batch.size() - 1U, std::memory_order_relaxed);
        }

        std::size_t pushed = 0;
        for (std::size_t i = 0; i < batch.size(); ++i) {
            const bool is_coalesced = batch_coalesced || (i > 0U);
            bool accepted = false;
            {
                std::lock_guard<std::mutex> lock(encode_mu_);
                if (encode_queue_.size() < kMaxEncodeQueue) {
                    encode_queue_.push_back({std::move(batch[i]), frame, capture_ms, is_coalesced});
                    accepted = true;
                }
            }
            if (accepted) {
                ++pushed;
            } else {
                EnqueueCompletion(
                    batch[i].client_token,
                    MakePipelineError("Capture encode queue is saturated", batch[i].submitted_at));
            }
        }

        if (pushed > 1U) {
            encode_cv_.notify_all();
        } else if (pushed == 1U) {
            encode_cv_.notify_one();
        }
    }

    driver.Disconnect();
}

void CapturePipeline::EncodeWorkerMain()
{
    EncodeScratch scratch;
    const EncodePolicy policy{
        config_.output_dir,
        config_.default_file_format,
        config_.max_retained_files,
        &prune_mu_,
    };

    while (true) {
        EncodeJob job;
        {
            std::unique_lock<std::mutex> lock(encode_mu_);
            while (!stopping_.load(std::memory_order_acquire) && encode_queue_.empty()) {
                encode_cv_.wait(lock);
            }

            if (stopping_.load(std::memory_order_acquire) && encode_queue_.empty()) {
                break;
            }

            job = std::move(encode_queue_.front());
            encode_queue_.pop_front();
        }

        CaptureReplyDto reply;
        std::string diag;
        const bool ok =
            EncodeAndDeliverFrame(*job.frame, job.pending.request, job.pending.delivery,
                                  job.pending.effective_format, policy, scratch, reply, &diag);
        if (!ok) {
            reply = MakePipelineError(std::move(diag), job.pending.submitted_at);
        } else {
            reply.capture_ms = job.capture_ms;
            reply.coalesced = job.coalesced;
            reply.total_ms =
                static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                               CaptureClock::now() - job.pending.submitted_at)
                                               .count());
            reply.active_workers = config_.worker_count;
            reply.total_captures = total_captures_.load(std::memory_order_relaxed);
            reply.coalesced_hits = coalesced_hits_.load(std::memory_order_relaxed);
        }

        EnqueueCompletion(job.pending.client_token, std::move(reply));
    }
}

} // namespace prism::capture
