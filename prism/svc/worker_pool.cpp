#include "prism/svc/transport.hpp"

#include <cerrno>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <sys/eventfd.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace prism::svc {

struct WorkerPool::Impl {
    struct Job {
        std::function<void()> work;
        std::function<void()> on_complete;
    };

    std::size_t max_queue{256};
    ScopedFd completion_fd;

    std::mutex queue_mutex;
    std::condition_variable queue_cv;
    std::deque<Job> pending_jobs;
    bool stopping{false};

    std::mutex done_mutex;
    std::deque<std::function<void()>> completions;

    std::vector<std::thread> workers;

    void RunWorker()
    {
        // Lower worker priority so IO/SQLite jobs never compete with prism-wm / Skia GLES.
        const int ignored = ::nice(10);
        (void)ignored;

        while (true) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(queue_mutex);
                queue_cv.wait(lock, [this]() { return stopping || !pending_jobs.empty(); });

                if (stopping && pending_jobs.empty()) {
                    return;
                }

                job = std::move(pending_jobs.front());
                pending_jobs.pop_front();
            }

            if (job.work) {
                try {
                    job.work();
                } catch (...) {
                }
            }

            if (job.on_complete) {
                {
                    std::lock_guard<std::mutex> lock(done_mutex);
                    completions.push_back(std::move(job.on_complete));
                }

                const std::uint64_t one = 1;
                const ssize_t ignored_write = ::write(completion_fd.Get(), &one, sizeof(one));
                (void)ignored_write;
            }
        }
    }
};

WorkerPool::WorkerPool(std::size_t thread_count, std::size_t max_queue)
    : impl_(std::make_unique<Impl>())
{
    impl_->max_queue = max_queue > 0 ? max_queue : 64;
    impl_->completion_fd.Reset(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));

    const std::size_t count = thread_count > 0 ? thread_count : 2;
    impl_->workers.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        impl_->workers.emplace_back(&Impl::RunWorker, impl_.get());
    }
}

WorkerPool::~WorkerPool()
{
    {
        std::lock_guard<std::mutex> lock(impl_->queue_mutex);
        impl_->stopping = true;
    }

    impl_->queue_cv.notify_all();
    for (auto &worker : impl_->workers) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

int WorkerPool::CompletionFd() const noexcept
{
    return impl_->completion_fd.Get();
}

bool WorkerPool::Submit(std::function<void()> work, std::function<void()> on_complete)
{
    {
        std::lock_guard<std::mutex> lock(impl_->queue_mutex);
        if (impl_->stopping || impl_->pending_jobs.size() >= impl_->max_queue) {
            return false;
        }
        impl_->pending_jobs.push_back({std::move(work), std::move(on_complete)});
    }

    impl_->queue_cv.notify_one();
    return true;
}

void WorkerPool::DrainCompletions()
{
    std::uint64_t count = 0;
    while (::read(impl_->completion_fd.Get(), &count, sizeof(count)) > 0) {
    }

    std::deque<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock(impl_->done_mutex);
        batch.swap(impl_->completions);
    }

    for (auto &fn : batch) {
        if (fn) {
            fn();
        }
    }
}

} // namespace prism::svc
