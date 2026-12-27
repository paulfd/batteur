#pragma once

#include "../ui/StandaloneSettings.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <sfizz.hpp>
#include <string>
#include <thread>
#include <vector>

namespace batteur::standalone {

/**
 * @brief Manages the 4 bundled AVL Drumkits Balanced SFZs and custom SFZ loading.
 *
 * Loads SFZ instruments on a dedicated background thread into a staging
 * `sfz::Sfizz` instance, swaps onto the audio thread atomically without blocking,
 * and rings out the previous kit until its active voices reach zero.
 */
class KitManager {
public:
    static constexpr int kMaxBlockFrames = 256;

    KitManager();
    ~KitManager();

    KitManager(const KitManager&) = delete;
    KitManager& operator=(const KitManager&) = delete;

    const std::vector<ui::StandaloneSettings::KitInfo>& kits() const noexcept { return kits_; }
    std::string kitPathForId(const std::string& id) const;
    std::string kitIdForPath(const std::string& path) const;

    void prepare(double sampleRate);
    void requestKit(const std::string& kitId);
    void requestSfzFile(const std::string& path);
    /// Blocks until any queued load completes (for tests / shutdown).
    void waitForLoad();

    std::string currentKitId() const;
    std::string sfzPath() const;
    bool loading() const noexcept { return loading_.load(std::memory_order_acquire); }
    std::string lastError() const;

    void setVolume(float gain) noexcept;
    float volume() const noexcept { return targetVolume_.load(std::memory_order_relaxed); }

    /// Triggers a short fade-out + allSoundOff on the audio thread.
    void requestSilence() noexcept { silenceRequested_.store(true, std::memory_order_release); }

    // --- Audio thread only ---
    void noteOn(int delay, uint8_t key, float velocity) noexcept;
    void noteOff(int delay, uint8_t key) noexcept;
    void renderBlock(float* left, float* right, int frames) noexcept;

    // --- Non-RT maintenance (call from App::update()) ---
    void flushRetired();

private:
    struct SynthSlot {
        std::unique_ptr<sfz::Sfizz> synth;
        std::string path;
        std::string kitId;
    };

    struct LoadReq {
        std::string path;
        std::string kitId;
        double sampleRate = 48000.0;
        bool valid = false;
    };

    void workerLoop();
    void retireSlot(SynthSlot* slot) noexcept;
    void applyPendingSwap() noexcept;
    static std::string findKitsDir();

    std::vector<ui::StandaloneSettings::KitInfo> kits_;
    std::string kitsDir_;

    std::atomic<double> sampleRate_ { 48000.0 };
    std::atomic<float> targetVolume_ { 0.8f };
    float currentVolume_ = 0.8f;
    std::atomic<bool> silenceRequested_ { false };

    // Owned by audio thread
    SynthSlot* active_ = nullptr;
    SynthSlot* previous_ = nullptr;
    std::array<float, kMaxBlockFrames> tailL_ {};
    std::array<float, kMaxBlockFrames> tailR_ {};

    // Single-slot worker -> audio handoff
    std::atomic<SynthSlot*> ready_ { nullptr };

    // Retired ring (audio -> worker/UI)
    static constexpr size_t kRetiredCap = 8;
    std::array<SynthSlot*, kRetiredCap> retired_ {};
    std::atomic<size_t> retireWrite_ { 0 };
    std::atomic<size_t> retireRead_ { 0 };
    std::mutex retireMutex_;

    // Worker coordination
    std::mutex reqMutex_;
    std::condition_variable reqCv_;
    LoadReq pendingReq_;
    bool stopWorker_ = false;
    std::thread worker_;

    std::atomic<bool> loading_ { false };
    mutable std::mutex metaMutex_;
    std::string currentKitId_;
    std::string currentPath_;
    std::string lastError_;
};

} // namespace batteur::standalone
