#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace batteur::standalone {

class AudioOutput {
public:
    struct Settings {
        std::string system; // empty = automatic
        std::string device; // empty = system default
        uint32_t bufferSize = 0; // 0 = automatic
        uint32_t sampleRate = 0; // 0 = device default
    };

    class Client {
    public:
        virtual ~Client() = default;
        virtual void prepareAudio(uint32_t sampleRate) = 0;
        virtual void renderAudio(float* interleavedStereo, uint32_t frames) = 0;
        virtual void finishAudio() = 0;
    };

    explicit AudioOutput(Client& client);
    ~AudioOutput();
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    bool open(const Settings& settings);
    void close();
    bool running() const;

    static std::vector<std::string> systems();
    std::vector<std::string> devices() const;
    const std::string& status() const noexcept { return status_; }
    const std::string& details() const noexcept { return details_; }

private:
    struct Impl;
    bool openDevice(const Settings& settings);

    Client& client_;
    std::unique_ptr<Impl> impl_;
    std::atomic<bool> running_ { false };
    std::atomic<std::chrono::steady_clock::duration> lastRender_ {};
    std::string status_;
    std::string details_;
};

} // namespace batteur::standalone
