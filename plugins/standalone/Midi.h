#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace batteur::standalone {

struct MidiMessage {
    using Clock = std::chrono::steady_clock;
    std::array<uint8_t, 3> data {};
    Clock::time_point time {};
};

class MidiQueue {
public:
    void push(const MidiMessage& message)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const size_t write = write_.load(std::memory_order_relaxed);
        if (write - read_.load(std::memory_order_acquire) == messages_.size())
            return;

        messages_[write % messages_.size()] = message;
        write_.store(write + 1, std::memory_order_release);
    }

    bool pop(MidiMessage& message) noexcept
    {
        const size_t read = read_.load(std::memory_order_relaxed);
        if (read == write_.load(std::memory_order_acquire))
            return false;

        message = messages_[read % messages_.size()];
        read_.store(read + 1, std::memory_order_release);
        return true;
    }

    size_t received() const noexcept { return write_.load(std::memory_order_relaxed); }

private:
    std::array<MidiMessage, 2048> messages_ {};
    std::mutex mutex_;
    std::atomic<size_t> write_ { 0 };
    std::atomic<size_t> read_ { 0 };
};

class MidiInputs {
public:
    explicit MidiInputs(MidiQueue& queue, const std::string& choice = kAll);
    ~MidiInputs();
    MidiInputs(const MidiInputs&) = delete;
    MidiInputs& operator=(const MidiInputs&) = delete;

    static constexpr const char* kAll = "all";
    static constexpr const char* kNone = "none";

    static std::string idOf(const std::string& name) { return kPortPrefix + name; }
    static std::string portOf(const std::string& id);
    static bool isChoice(const std::string& id) { return id == kAll || id == kNone || !portOf(id).empty(); }

    void choose(const std::string& id);
    void update();

    std::vector<std::string> ports() const;
    const std::string& status() const noexcept { return status_; }
    bool connected() const;

private:
    static constexpr const char* kPortPrefix = "port:";

    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string status_;
};

} // namespace batteur::standalone
