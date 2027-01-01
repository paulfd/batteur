#pragma once

#include "VariedBeat.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace batteur::plugin {

constexpr double kDoubleTapSeconds = 0.75;
constexpr double kHoldInitialSeconds = 0.75;
constexpr double kHoldStepMinSeconds = 0.85;
constexpr double kHoldStepMaxSeconds = 1.20;
constexpr uint8_t kDefaultAccentNote = 49;
constexpr float kDefaultAccentVelocity = 0.787f;
constexpr float kMinTempo = 20.0f;
constexpr float kMaxTempo = 300.0f;
constexpr float kDefaultTempo = 120.0f;

/// Tempo-clamped hold step per part tier (two quarter beats, clamped to [0.85s, 1.20s]).
inline double holdStepSeconds(double bpm) noexcept
{
    const double safeBpm = (std::isfinite(bpm) && bpm > 0.0) ? bpm : static_cast<double>(kDefaultTempo);
    return std::clamp(120.0 / safeBpm, kHoldStepMinSeconds, kHoldStepMaxSeconds);
}

/// Encodes held duration in tier units (0..1 = initial hold, 1..numParts = stepped part tiers).
inline float holdProgress(double heldSeconds, double bpm, int numParts) noexcept
{
    if (heldSeconds <= 0.0)
        return 0.0f;

    const double maxSteps = static_cast<double>(std::max(1, numParts));
    if (heldSeconds < kHoldInitialSeconds)
        return static_cast<float>(std::clamp(heldSeconds / kHoldInitialSeconds, 0.0, maxSteps));

    const double step = holdStepSeconds(bpm);
    const double progress = 1.0 + (heldSeconds - kHoldInitialSeconds) / step;
    return static_cast<float>(std::clamp(progress, 0.0, maxSteps));
}

/// Maps tier-unit progress to 0 = fill, 1..numParts-1 = part offset, numParts = cancel.
inline int holdTier(double progress, int numParts) noexcept
{
    return numParts > 1 ? std::min(std::max(0, static_cast<int>(progress)), numParts) : 0;
}

constexpr const char* kDefaultBeatId = "Rock.json";

/// Keyswitch MIDI trigger notes (C0..G#0), clear of GM/AVL drum ranges (26..87).
constexpr uint8_t kTriggerMain = 12; // C0 (momentary press/release)
constexpr uint8_t kTriggerStart = 13; // C#0
constexpr uint8_t kTriggerStartNoIntro = 14; // D0
constexpr uint8_t kTriggerFill = 15; // D#0
constexpr uint8_t kTriggerBreak = 16; // E0
constexpr uint8_t kTriggerNextPart = 17; // F0
constexpr uint8_t kTriggerAccent = 18; // F#0 (note-on/note-off)
constexpr uint8_t kTriggerEnding = 19; // G0
constexpr uint8_t kTriggerAllOff = 20; // G#0
constexpr uint8_t kFirstTriggerNote = kTriggerMain;
constexpr uint8_t kLastTriggerNote = kTriggerAllOff;

inline const char* midiTriggerName(uint8_t note) noexcept
{
    switch (note) {
    case kTriggerMain: return "Main Switch";
    case kTriggerStart: return "Start";
    case kTriggerStartNoIntro: return "Start (No Intro)";
    case kTriggerFill: return "Fill In";
    case kTriggerBreak: return "Break";
    case kTriggerNextPart: return "Next Part";
    case kTriggerAccent: return "Accent";
    case kTriggerEnding: return "Ending";
    case kTriggerAllOff: return "Stop Now";
    default: return nullptr;
    }
}

enum class Status : int {
    Stopped = 0,
    Intro = 1,
    Playing = 2,
    Fill = 3,
    Next = 4,
    Ending = 5
};

inline const char* statusName(Status status) noexcept
{
    switch (status) {
    case Status::Stopped: return "Stopped";
    case Status::Intro: return "Intro";
    case Status::Playing: return "Playing";
    case Status::Fill: return "Fill-in";
    case Status::Next: return "Transition";
    case Status::Ending: return "Ending";
    }

    return "Stopped";
}

enum class BeatOrigin {
    None = 0,
    Bundled = 1,
    File = 2
};

struct PartInfo {
    std::string name;
    int numFills = 0;
    bool hasTransition = false;
    bool hasAccent = false;
    uint8_t accentNote = kDefaultAccentNote;
    float accentVelocity = kDefaultAccentVelocity;
};

struct BeatInfo {
    std::string name;
    std::string group;
    std::string author;
    std::string license;
    std::string source;
    std::string comment;
    std::string idOrPath;
    BeatOrigin origin = BeatOrigin::None;
    float bpm = kDefaultTempo;
    int timeNum = 4;
    int timeDenom = 4;
    bool hasIntro = false;
    bool hasEnding = false;
    bool hasBreak = false;
    std::vector<PartInfo> parts;
    std::vector<VariedSequence> loops; // The main loop of each part
    std::array<bool, 128> usedNotes {};
};

inline float clampTempo(double bpm) noexcept
{
    if (!std::isfinite(bpm) || bpm <= 0.0)
        return kDefaultTempo;

    return static_cast<float>(std::clamp(bpm, static_cast<double>(kMinTempo), static_cast<double>(kMaxTempo)));
}

inline float beatTempo(const BeatInfo& info) noexcept
{
    return clampTempo(std::round(static_cast<double>(info.bpm)));
}

enum class SwapMode : uint8_t {
    Immediate = 0,
    NextBarLine = 1
};

struct BeatStatus {
    BeatOrigin origin = BeatOrigin::None;
    std::string idOrPath;
    bool loaded = false;
    bool failed = false;
    std::string error;
    uint32_t serial = 0;
    bool hasPending = false;
    BeatOrigin pendingOrigin = BeatOrigin::None;
    std::string pendingIdOrPath;
    std::string pendingName;
};

struct PlaybackState {
    Status status = Status::Stopped;
    int partIndex = 0;
    int fillIndex = 0;
    float barPosition = 0.0f;
    float sequencePosition = 0.0f; // In beats, as barPosition, but from the start of the loop or fill
    float effectiveTempo = kDefaultTempo;
    bool tempoCustomized = false;
    bool mainHeld = false;
    float mainHoldProgress = 0.0f;
    bool transportPlaying = false;
};

struct HitEvent {
    uint8_t note = 0;
    float velocity = 0.0f;
    float barPosition = 0.0f;
};

/// Lock-free single-producer / single-consumer fixed-capacity ring for live hits.
class HitQueue {
public:
    static constexpr uint32_t kCapacity = 64;

    bool push(const HitEvent& event) noexcept
    {
        const uint32_t write = write_.load(std::memory_order_relaxed);
        const uint32_t read = read_.load(std::memory_order_acquire);
        if (write - read >= kCapacity)
            return false;

        events_[write % kCapacity] = event;
        write_.store(write + 1, std::memory_order_release);
        return true;
    }

    bool pop(HitEvent& out) noexcept
    {
        const uint32_t read = read_.load(std::memory_order_relaxed);
        const uint32_t write = write_.load(std::memory_order_acquire);
        if (read == write)
            return false;

        out = events_[read % kCapacity];
        read_.store(read + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<HitEvent, kCapacity> events_ {};
    std::atomic<uint32_t> read_ { 0 };
    std::atomic<uint32_t> write_ { 0 };
};

/// In-place stable insertion sort by timestamp. Never allocates heap memory
/// (unlike std::stable_sort) and runs in O(N) on nearly-sorted event blocks.
template <typename Container, typename TimeGetter>
void insertionSortByTime(Container& container, TimeGetter&& getTime) noexcept
{
    const size_t n = container.size();
    for (size_t i = 1; i < n; ++i) {
        auto key = container[i];
        const auto keyTime = getTime(key);
        size_t j = i;
        while (j > 0 && getTime(container[j - 1]) > keyTime) {
            container[j] = container[j - 1];
            --j;
        }
        container[j] = key;
    }
}

enum class ParamId {
    MainSwitch = 0,
    AccentSwitch,
    BreakSwitch,
    AccentNote,
    Tempo,
    TempoSync,
    TransportSync,
    MidiTriggers,
    MidiPassthrough,
    OutputChannel,
    Busyness, // The feel, from -1 to 1, see feelOf()
    Intensity,
    Tightness,
    kCount
};

constexpr size_t kParamCount = static_cast<size_t>(ParamId::kCount);

/// How loose the drummer is at 0, as no drummer is as regular as the written beats
constexpr float kNaturalLooseness = 0.25f;

/// What the player gets from the parameters. Its tightness is at 0 for the written timing.
inline Settings feelOf(float busyness, float intensity, float tightness) noexcept
{
    const float range = tightness < 0.0f ? 1.0f - kNaturalLooseness : 1.0f + kNaturalLooseness;
    return { busyness, intensity, tightness * range - kNaturalLooseness };
}

enum class Action : uint8_t {
    Start = 1,
    StartWithoutIntro,
    Fill,
    Break,
    NextPart,
    Ending,
    AllOff,
    AccentOn,
    AccentOff,
    MainPress,
    MainRelease
};

enum class LogLevel {
    Error,
    Warning,
    Note
};

} // namespace batteur::plugin
