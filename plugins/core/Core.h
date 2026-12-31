#pragma once

#include "VariedBeat.h"
#include "Host.h"
#include "Player.h"
#include "RetireQueue.h"
#include "Types.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace batteur::plugin {

enum class WorkTag : uint8_t {
    Load = 1,
    Retire = 2
};

/// Shared format-independent engine behind the LV2 and CLAP plugins.
///
/// Threading rules:
/// - `process()`, `setParam()`, `triggerAction()`, `handleMidiNote()`,
///   `setTransport()`, `setSampleRate()`, `reset()`, and `syncSwitches()` run
///   on the audio thread (or while the plugin is inactive). They never allocate
///   heap memory, perform file I/O, throw, or block on locks.
/// - `loadBeat()` parses a beat on a non-RT thread (LV2 worker or CLAP main
///   thread) and stages it in the single-slot ready handoff. A newer load
///   always overwrites an older unconsumed one.
/// - `queueLoad()` + `work()` let LV2 defer `state:restore` parsing to its
///   worker thread without calling `schedule_work()` outside `run()`.
/// - `applyPendingReadyBeatInactive()` may only be called when audio processing
///   is inactive (e.g., during init or while deactivated).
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
    void setParam(ParamId id, float value);
    void triggerAction(Action action);
    /// Returns true if the note was consumed as a MIDI trigger keyswitch.
    bool handleMidiNote(bool isNoteOn, uint8_t channel, uint8_t key, float velocity);
    void setTransport(bool playing, double bpm, bool hasBpm);
    void process(int frames);
    /// Releases any held accent note without resetting the player.
    void releaseAccent();
    /// Stops playback, releases all active notes, and resets edge-tracking state.
    void reset();
    /// Synchronizes momentary switch flags without firing actions (for state restore).
    void syncSwitches(bool main, bool accent, bool brk) noexcept;

    // --- Loading & retirement (any non-RT thread) ---
    /// Parses a beat immediately on the calling non-RT thread and stages it for
    /// the audio thread to swap in on the next `process()` (or at the next bar
    /// line when `mode == SwapMode::NextBarLine` and playback is active).
    bool loadBeat(
        BeatOrigin origin,
        std::string_view idOrPath,
        SwapMode mode = SwapMode::Immediate,
        bool adoptBeatTempo = false);
    /// Cancels an unconsumed queued beat without interrupting playback.
    void cancelPendingBeat();
    /// Clears any user tempo customization and returns to the active beat's tempo.
    void resetTempoToBeat();
    /// Stores a pending load request without calling Host::scheduleWork().
    void queueLoad(BeatOrigin origin, std::string_view idOrPath, SwapMode mode = SwapMode::Immediate, bool adoptBeatTempo = false);
    /// Convenience wrapper for file loads during LV2 state:restore.
    void queueFileLoad(std::string_view path, SwapMode mode = SwapMode::Immediate, bool adoptBeatTempo = false)
    {
        queueLoad(BeatOrigin::File, path, mode, adoptBeatTempo);
    }
    /// Runs inside the LV2 worker thread.
    void work(const void* data, uint32_t size);
    /// Frees any retired beat objects queued by the audio thread.
    void flushRetired();
    /// Applies any staged beat synchronously when audio is inactive.
    bool applyPendingReadyBeatInactive();

    // --- Audio-thread lock-free beat info (valid until next process() call) ---
    const BeatInfo* activeBeatInfo() const noexcept { return active_ ? active_->info.get() : nullptr; }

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
    bool takeTempoChanged() noexcept { return tempoChanged_.exchange(false, std::memory_order_acq_rel); }
    uint32_t beatLoadSerial() const noexcept { return beatLoadSerial_.load(std::memory_order_acquire); }

private:
    struct LoadRequest {
        BeatOrigin origin = BeatOrigin::None;
        std::string idOrPath;
        uint32_t serial = 0;
        SwapMode mode = SwapMode::Immediate;
        bool adoptBeatTempo = false;
    };

    struct LoadResult {
        std::shared_ptr<const VariedBeat> beat;
        std::shared_ptr<const BeatInfo> info;
        BeatOrigin origin = BeatOrigin::None;
        std::string idOrPath;
        bool failed = false;
        std::string error;
        uint32_t serial = 0;
        SwapMode mode = SwapMode::Immediate;
        bool adoptBeatTempo = false;
    };

    struct ReadyBeat {
        std::shared_ptr<const VariedBeat> beat;
        std::shared_ptr<const BeatInfo> info;
        uint32_t serial = 0;
        SwapMode mode = SwapMode::Immediate;
        bool adoptBeatTempo = false;
    };

    static std::shared_ptr<const BeatInfo> buildBeatInfo(
        const VariedBeat& beat, BeatOrigin origin, const std::string& idOrPath);
    LoadResult executeLoad(const LoadRequest& request) const;
    bool publishLoadResult(LoadResult& result);
    bool applyPendingReadyBeat(bool scheduleRetire, bool allowNextBarLine);
    void applyPendingResetTempo();
    void advance(int frames);
    bool installBeat(ReadyBeat* incoming, bool scheduleRetire, bool startWithoutIntro);
    bool retireBeat(ReadyBeat* old, bool scheduleRetire);
    void clearPendingStatusLocked() const;
    void promotePendingInfoLocked() const;
    int samplesToBarLine() noexcept;
    void flushActiveNotes();
    void handleAction(Action action);
    void handleMainSwitch(bool pressed);
    void handleAccentSwitch(bool pressed);
    void handleBreakSwitch(bool pressed);
    void applyEffectiveTempo();
    void publishPlaybackState() noexcept;
    void scheduleTag(WorkTag tag);

    Host& host_;
    Player player_;

    // Owned by the audio thread (never deleted on the audio thread).
    ReadyBeat* active_ = nullptr;
    ReadyBeat* queuedBeat_ = nullptr;

    // Published snapshot for non-RT threads (UI, Midnam, InlineDisplay, save).
    mutable std::mutex infoMutex_;
    mutable std::shared_ptr<const BeatInfo> publishedInfo_;
    mutable BeatStatus publishedStatus_;
    mutable std::shared_ptr<const BeatInfo> pendingInfo_;
    mutable uint32_t pendingSerial_ = 0;

    // Pending load requests (LV2 state:restore -> worker thread).
    mutable std::mutex requestMutex_;
    LoadRequest pendingRequest_;
    std::atomic<uint32_t> nextSerial_ { 0 };

    // Serializes worker/main-thread parsing so rapid loads stay ordered.
    std::mutex loadMutex_;

    // Completed load handoff (non-RT thread -> audio thread, lock-free atomic swap).
    std::atomic<ReadyBeat*> readyBeat_ { nullptr };

    // Retired objects (audio thread SPSC producer -> non-RT thread consumer).
    RetireQueue<ReadyBeat, 16> retireQueue_;

    // Live hit queue (audio thread -> UI).
    HitQueue hitQueue_;

    // Parameters (atomic copies for lock-free reads from any thread).
    std::array<std::atomic<float>, kParamCount> params_ {};

    // Audio-thread active note tracking (prevents hanging notes on stop/swap).
    std::array<bool, 128> activeNotes_ {};

    // Audio-thread playback & gesture tracking.
    double sampleRate_ = 48000.0;
    int internalNoteOffset_ = 0;
    float knobTempo_ = kDefaultTempo;
    float hostTempo_ = kDefaultTempo;
    bool tempoSync_ = false;
    bool tempoCustomized_ = false;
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

    // Cross-thread request flags (UI/non-RT -> audio thread).
    std::atomic<bool> resetTempoRequested_ { false };
    std::atomic<uint32_t> cancelUpToSerial_ { 0 };
    std::atomic<uint32_t> appliedBeatSerial_ { 0 };

    // Atomic snapshots for UI / InlineDisplay / ModHmi.
    std::atomic<int> stateStatus_ { static_cast<int>(Status::Stopped) };
    std::atomic<int> statePartIndex_ { 0 };
    std::atomic<int> stateFillIndex_ { 0 };
    std::atomic<float> stateBarPosition_ { 0.0f };
    std::atomic<float> stateSequencePosition_ { 0.0f };
    std::atomic<float> stateEffectiveTempo_ { kDefaultTempo };
    std::atomic<bool> stateTempoCustomized_ { false };
    std::atomic<bool> stateMainHeld_ { false };
    std::atomic<float> stateMainHoldProgress_ { 0.0f };
    std::atomic<bool> stateTransportPlaying_ { false };

    // Notifications for plugin hosts.
    std::atomic<bool> beatChanged_ { false };
    std::atomic<bool> partChanged_ { false };
    std::atomic<bool> tempoChanged_ { false };
    std::atomic<uint32_t> beatLoadSerial_ { 0 };
};

} // namespace batteur::plugin
