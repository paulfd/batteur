#pragma once

#include "RtSemaphore.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace batteur::clap {

/// Background worker thread with an RT-safe SPSC ring buffer for audio-thread
/// messages and a task queue for non-RT main-thread work.
class Worker {
public:
    using Handler = std::function<void(const void*, uint32_t)>;

    explicit Worker(Handler handler)
        : handler_(std::move(handler))
        , buffer_(kCapacity)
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

    /// Send a message without blocking or allocating. Single producer only.
    bool send(const void* data, uint32_t size) noexcept
    {
        const size_t write = write_.load(std::memory_order_relaxed);
        const size_t read = read_.load(std::memory_order_acquire);
        if (sizeof(size) + size > kCapacity - (write - read))
            return false;

        copyIn(write, &size, sizeof(size));
        copyIn(write + sizeof(size), data, size);
        write_.store(write + sizeof(size) + size, std::memory_order_release);
        semaphore_.post();
        return true;
    }

    /// Queue a non-RT task to execute on the worker thread.
    void post(std::function<void()> task)
    {
        numTasks_.fetch_add(1, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(tasksMutex_);
            tasks_.push_back(std::move(task));
        }
        semaphore_.post();
    }

    /// Wait until all queued messages and tasks have finished.
    void wait() const
    {
        while (numTasks_.load(std::memory_order_acquire) > 0
            || read_.load(std::memory_order_acquire) != write_.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    }

private:
    static constexpr size_t kCapacity = 1 << 14;

    void run()
    {
        std::vector<char> message;
        while (true) {
            semaphore_.wait();
            if (quit_.load(std::memory_order_acquire))
                return;

            if (runTask())
                continue;

            const size_t read = read_.load(std::memory_order_relaxed);
            const size_t write = write_.load(std::memory_order_acquire);
            if (read == write)
                continue;

            uint32_t size = 0;
            copyOut(read, &size, sizeof(size));
            message.resize(size);
            copyOut(read + sizeof(size), message.data(), size);
            handler_(message.data(), size);
            read_.store(read + sizeof(size) + size, std::memory_order_release);
        }
    }

    bool runTask()
    {
        std::function<void()> task;
        {
            std::lock_guard<std::mutex> lock(tasksMutex_);
            if (tasks_.empty())
                return false;

            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        task();
        numTasks_.fetch_sub(1, std::memory_order_release);
        return true;
    }

    void copyIn(size_t position, const void* data, size_t size) noexcept
    {
        const size_t offset = position % kCapacity;
        const size_t first = std::min(size, kCapacity - offset);
        std::memcpy(&buffer_[offset], data, first);
        if (size > first)
            std::memcpy(&buffer_[0], static_cast<const char*>(data) + first, size - first);
    }

    void copyOut(size_t position, void* data, size_t size) const noexcept
    {
        const size_t offset = position % kCapacity;
        const size_t first = std::min(size, kCapacity - offset);
        std::memcpy(data, &buffer_[offset], first);
        if (size > first)
            std::memcpy(static_cast<char*>(data) + first, &buffer_[0], size - first);
    }

    Handler handler_;
    std::vector<char> buffer_;
    std::atomic<size_t> write_ { 0 };
    std::atomic<size_t> read_ { 0 };
    std::mutex tasksMutex_;
    std::deque<std::function<void()>> tasks_;
    std::atomic<int> numTasks_ { 0 };
    std::atomic<bool> quit_ { false };
    plugin::RtSemaphore semaphore_;
    std::thread thread_;
};

} // namespace batteur::clap
