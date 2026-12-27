#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>

namespace batteur::plugin {

/// Lock-free SPSC retirement ring: the audio thread pushes pointers without
/// blocking or allocating, and a non-RT thread deletes them via flush().
template <typename T, size_t Capacity>
class RetireQueue {
public:
    RetireQueue() = default;
    ~RetireQueue() { flush(); }

    RetireQueue(const RetireQueue&) = delete;
    RetireQueue& operator=(const RetireQueue&) = delete;

    /// Available slots (audio thread / producer side).
    size_t freeSlots() const noexcept
    {
        const size_t w = write_.load(std::memory_order_relaxed);
        const size_t r = read_.load(std::memory_order_acquire);
        const size_t used = w - r;
        return used >= Capacity ? 0 : (Capacity - used);
    }

    /// Queues a retired object for deletion. Returns false if full.
    bool push(T* ptr) noexcept
    {
        if (!ptr)
            return true;

        const size_t w = write_.load(std::memory_order_relaxed);
        const size_t r = read_.load(std::memory_order_acquire);
        if (w - r >= Capacity)
            return false;

        ring_[w % Capacity] = ptr;
        write_.store(w + 1, std::memory_order_release);
        return true;
    }

    /// Deletes all retired objects (non-RT threads only).
    void flush()
    {
        std::lock_guard<std::mutex> lock(flushMutex_);
        size_t r = read_.load(std::memory_order_relaxed);
        const size_t w = write_.load(std::memory_order_acquire);
        while (r != w) {
            T* old = ring_[r % Capacity];
            ring_[r % Capacity] = nullptr;
            ++r;
            read_.store(r, std::memory_order_release);
            delete old;
        }
    }

private:
    std::array<T*, Capacity> ring_ {};
    std::atomic<size_t> write_ { 0 };
    std::atomic<size_t> read_ { 0 };
    std::mutex flushMutex_;
};

} // namespace batteur::plugin
