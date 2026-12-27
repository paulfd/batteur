#pragma once

#include "BeatDescription.h"
#include "Host.h"
#include "Player.h"
#include "Types.h"
#include "atomic_queue/atomic_queue.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace batteur::plugin {

enum class WorkTag : uint8_t {
    Load = 1,
    Retire = 2
};

/// Shared format-independent engine behind the LV2 and CLAP plugins.
///
/// Threading rules:
/// - `process()`, `setParam()`, `handleMidiNote()`, `setTransport()`, and
///   `setSampleRate()` run on the audio thread (or while audio is inactive).
///   They never allocate heap memory, do file I/O, throw, or block on locks.
/// - `requestLoadBundled()` and `requestLoadFile()` may be called from any
///   non-RT thread (or the main thread); heavy parsing runs in `work()`.
/// - `work()` runs on a background worker thread and coalesces rapid requests.
/// - `loadSync()` runs any pending load and applies it immediately (only for
///   init, offline rendering, or while audio processing is stopped).
/// - `beatInfo()`, `beatStatus()`, `playbackState()`, `drainHits()`, and
///   `paramValue()` are safe to call from any thread.
class Core {
public:
    explicit Core(Host& host);
    ~Core();

    Core(const Core&) = delete;
    Core& operator=(const Core&) = delete;

    // --- Audio thread (or while deactivated) ---
    void setSampleRate(double sampleRate);
    void setParam(ParamId id, float value, int delay = 0);
    void triggerAction(Action action, int delay = 0);
    /// Returns true if the note was consumed as a MIDI trigger keyswitch.
    bool handleMidiNote(int delay, bool isNoteOn, uint8_t channel, uint8_t key, float velocity);
    void setTransport(bool playing, double bpm, bool hasBpm);
    void process(int frames);
    /// Releases any held accent note without resetting the player.
    void releaseAccent(int delay = 0);

    // --- Loading (any non-RT thread) ---
    bool requestLoadBundled(std::string_view id);
    bool requestLoadFile(std::string_view path);
    /// Runs inside the LV2 worker thread or CLAP background worker.
    void work(const void* data, uint32_t size);
    /// Enqueues and runs a file load directly on the current worker thread.
    void workLoadFile(std::string_view path);
    /// Synchronously executes a pending load and swaps it into the player.
    /// Only call when audio processing is stopped or during init.
    bool loadSync();
    /// Convenience helpers for init / offline state restore.
    bool loadBundledSync(std::string_view id);
    bool loadFileSync(std::string_view path);

    // --- Thread-safe action queue (UI / main thread -> audio thread) ---
    bool postAction(Action action) noexcept;

    // --- Audio-thread lock-free beat info (valid until next process() call) ---
    const BeatInfo* activeBeatInfo() const noexcept { return activeInfo_.get(); }

    // --- Thread-safe state inspection ---
    std::shared_ptr<const BeatInfo> beatInfo() const;
    BeatStatus beatStatus() const;
    PlaybackState playbackState() const noexcept;
    size_t drainHits(HitEvent* out, size_t maxCount) noexcept;
    float paramValue(ParamId id) const noexcept;
    double sampleRate() const noexcept { return sampleRate_; }

    /// Consumes edge-triggered flags indicating what changed on the audio thread.
    bool takeBeatChanged() noexcept { return beatChanged_.exchange(false, std::memory_order_acq_rel); }
    bool takePartChanged() noexcept { return partChanged_.exchange(false, std::memory_order_acq_rel); }
    bool takeBeatFailed() noexcept { return beatFailed_.exchange(false, std::memory_order_acq_rel); }
    uint32_t beatLoadSerial() const noexcept { return beatLoadSerial_.load(std::memory_order_acquire); }

private:
    struct LoadRequest {
        BeatOrigin origin = BeatOrigin::None;
        std::string idOrPath;
        uint32_t serial = 0;
    };

    struct LoadResult {
        std::shared_ptr<const BeatDescription> beat;
        std::shared_ptr<const BeatInfo> info;
        BeatOrigin origin = BeatOrigin::None;
        std::string idOrPath;
        bool loaded = false;
        bool failed = false;
        std::string error;
        uint32_t serial = 0;
    };

    static std::shared_ptr<const BeatInfo> buildBeatInfo(
        const BeatDescription& beat, BeatOrigin origin, const std::string& idOrPath);
    LoadResult executeLoad(const LoadRequest& request) const;
    void applyLoadedBeat(LoadResult& result);
    void applyPendingReadyBeat();
    void retireBeatAndInfo(std::shared_ptr<const BeatDescription>&& beat, std::shared_ptr<const BeatInfo>&& info);
    void flushRetired();
    void handleAction(Action action, int delay);
    void handleMainSwitch(bool pressed, int delay);
    void handleAccentSwitch(bool pressed, int delay);
    void handleBreakSwitch(bool pressed);
    void applyEffectiveTempo();
    void publishPlaybackState() noexcept;
    void scheduleTag(WorkTag tag);
    void enqueueLoad(BeatOrigin origin, std::string_view idOrPath);

    Host& host_;
    Player player_;

    // Owned by the audio thread (never dropped to refcount 0 on the audio thread).
    std::shared_ptr<const BeatDescription> activeBeat_;
    std::shared_ptr<const BeatInfo> activeInfo_;

    // Published snapshot for non-RT threads (UI, Midnam, InlineDisplay, save).
    mutable std::mutex infoMutex_;
    std::shared_ptr<const BeatInfo> publishedInfo_;
    BeatStatus publishedStatus_;

    // Pending load requests (main/host thread -> worker thread).
    mutable std::mutex requestMutex_;
    LoadRequest pendingRequest_;
    uint32_t nextSerial_ = 0;
    std::atomic<uint32_t> pendingSerial_ { 0 };

    // Serializes worker-side parsing so rapid loads stay ordered.
    std::mutex loadMutex_;

    // Completed load handoff (worker thread -> audio thread via try_to_lock).
    std::mutex readyMutex_;
    LoadResult readyResult_;
    std::atomic<bool> hasReady_ { false };

    // Retired objects (audio thread -> worker thread for deallocation).
    static constexpr size_t kRetiredCapacity = 16;
    std::mutex retireMutex_;
    std::array<std::shared_ptr<const BeatDescription>, kRetiredCapacity> retiredBeats_;
    std::array<std::shared_ptr<const BeatInfo>, kRetiredCapacity> retiredInfos_;
    size_t retiredCount_ = 0;

    // Cross-thread action queue (UI -> audio thread).
    using ActionQueue = atomic_queue::AtomicQueue<Action, 32, Action {}, false, false, false, true>;
    ActionQueue actionQueue_;

    // Live hit queue (audio thread -> UI).
    HitQueue hitQueue_;

    // Parameters (atomic copies for lock-free reads from any thread).
    std::array<std::atomic<float>, kParamCount> params_ {};

    // Audio-thread playback & gesture tracking.
    double sampleRate_ = 48000.0;
    float knobTempo_ = kDefaultTempo;
    float hostTempo_ = kDefaultTempo;
    bool tempoSync_ = false;
    bool transportSync_ = false;
    bool midiTriggers_ = true;
    bool midiPassthrough_ = true;
    uint8_t outputChannel_ = 0;
    uint8_t fallbackAccentNote_ = kDefaultAccentNote;
    bool transportPlaying_ = false;

    bool mainSwitchState_ = false;
    bool accentSwitchState_ = false;
    bool breakSwitchState_ = false;
    bool accentNoteActive_ = false;
    uint8_t activeAccentNote_ = kDefaultAccentNote;
    int64_t mainHoldSamples_ = 0;
    int64_t sinceMainDownSamples_ = 0;
    int lastPartIndex_ = 0;

    // Atomic snapshots for UI / InlineDisplay / ModHmi.
    std::atomic<int> stateStatus_ { static_cast<int>(Status::Stopped) };
    std::atomic<int> statePartIndex_ { 0 };
    std::atomic<int> stateFillIndex_ { 0 };
    std::atomic<float> stateBarPosition_ { 0.0f };
    std::atomic<float> stateEffectiveTempo_ { kDefaultTempo };
    std::atomic<bool> stateMainHeld_ { false };
    std::atomic<float> stateMainHoldProgress_ { 0.0f };
    std::atomic<bool> stateTransportPlaying_ { false };

    // Notifications for plugin hosts.
    std::atomic<bool> beatChanged_ { false };
    std::atomic<bool> partChanged_ { false };
    std::atomic<bool> beatFailed_ { false };
    std::atomic<uint32_t> beatLoadSerial_ { 0 };
};

} // namespace batteur::plugin
