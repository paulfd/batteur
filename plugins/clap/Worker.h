#pragma once

#include "Core.h"
#include "RtSemaphore.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <utility>

namespace batteur::clap {

/// Background worker thread driven by two atomic tag flags and a semaphore.
/// Safe for concurrent signals from multiple threads without locking or allocating.
class Worker {
public:
    using Handler = std::function<void(plugin::WorkTag)>;

    explicit Worker(Handler handler)
        : handler_(std::move(handler))
        , thread_([this] { run(); })
    {
    }

    ~Worker()
    {
        quit_.store(true, std::memory_order_release);
        semaphore_.post();
        thread_.join();
    }

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    /// Schedule a work tag without blocking or allocating. Multi-producer safe.
    bool signal(plugin::WorkTag tag) noexcept
    {
        if (tag == plugin::WorkTag::Load)
            pendingLoad_.store(true, std::memory_order_seq_cst);
        else if (tag == plugin::WorkTag::Retire)
            pendingRetire_.store(true, std::memory_order_seq_cst);
        else
            return false;

        semaphore_.post();
        return true;
    }

    /// Wait until all signaled work tags have finished executing.
    void wait() const
    {
        while (pendingLoad_.load(std::memory_order_seq_cst)
            || pendingRetire_.load(std::memory_order_seq_cst)
            || busy_.load(std::memory_order_seq_cst)) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    }

private:
    void run()
    {
        while (true) {
            semaphore_.wait();
            if (quit_.load(std::memory_order_acquire))
                return;

            while (true) {
                busy_.store(true, std::memory_order_seq_cst);
                const bool doLoad = pendingLoad_.exchange(false, std::memory_order_seq_cst);
                const bool doRetire = pendingRetire_.exchange(false, std::memory_order_seq_cst);
                if (!doLoad && !doRetire) {
                    busy_.store(false, std::memory_order_seq_cst);
                    break;
                }

                if (doLoad)
                    handler_(plugin::WorkTag::Load);

                if (doRetire)
                    handler_(plugin::WorkTag::Retire);

                busy_.store(false, std::memory_order_seq_cst);
            }
        }
    }

    Handler handler_;
    std::atomic<bool> pendingLoad_ { false };
    std::atomic<bool> pendingRetire_ { false };
    std::atomic<bool> busy_ { false };
    std::atomic<bool> quit_ { false };
    plugin::RtSemaphore semaphore_;
    std::thread thread_;
};

} // namespace batteur::clap
