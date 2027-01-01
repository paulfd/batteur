#pragma once
#include "NoteQueue.h"
#include "VariedBeat.h"
#include "atomic_queue/atomic_queue.h"
#include <atomic>
#include <mutex>
#include <vector>

namespace batteur {

class Player {
public:
    Player();
    /// The beat has to outlive its use by the player
    bool loadBeat(const VariedBeat& beat);
    const VariedBeat* getBeat() { return currentBeat; }
    double getTempo() { return 60.0 / secondsPerQuarter; }
    bool start();
    bool startWithoutIntro();
    bool stop();
    bool fillIn();
    bool playBreak();
    bool next();
    bool previous();
    bool goToPart(int partIndex);
    void tick(int sampleCount);
    bool isPlaying() const;
    void allOff();
    void setSampleRate(double sampleRate);
    void setTempo(double bpm);
    /// From -1 for the bare pulse to 1 for ornaments all around, as far as the tempo allows;
    /// 0 plays the beat as written
    void setBusyness(float busyness) noexcept;
    float getBusyness() const noexcept { return busyness; }
    /// From -1 for a soft touch to 1 for hard hits; 0 plays the beat as written
    void setIntensity(float intensity) noexcept;
    float getIntensity() const noexcept { return intensity; }
    /// The velocity of an accent that the host plays itself, at the current intensity
    float accentVelocity(float written) const;
    /// From -1 for a loose drummer to 1 for hits right on the grid of the beat, with its
    /// swing, and with even velocities; 0 plays the beat as written
    void setTightness(float tightness) noexcept;
    float getTightness() const noexcept { return tightness; }
    void setNoteCallback(NoteCallback cb);
    enum class State { Stopped, Intro, Playing, Fill, Next, Ending };
    State getState() const noexcept;
    double getBarPosition() const noexcept;
    double getSequencePosition() const noexcept;
    int getPartIndex() const noexcept;
    /// The fill that plays, or the next one to play outside of a fill
    int getFillIndex() const noexcept;
private:
    /// What an audio block covers, in quarters from the start of the current sequence
    struct Block {
        double start;
        double end;
        Settings settings;
    };

    void updateState();
    void _start(bool withIntro);
    void _stop();
    void _fillIn();
    void _playBreak();
    void _next(int targetPart);

    void reset();
    /// Go through the sequences up to the end of an audio block
    void advance(int sampleCount);
    /// The settings can bring some hits of the next block to this one
    void playEarlyHits(VariedSequence::const_iterator next, const Block& block);
    /// The note to play for a hit of the current sequence, never ahead of where it starts
    Note variationOf(const VariedNote& hit, const Settings& settings) const;
    void play(const VariedNote& hit, const Note& note, const Block& block);
    int delayOf(double timestamp, const Block& block) const noexcept;

    enum class Message : uint8_t { Start = 1, Stop, Fill, Next, Previous, GoToPart, Break, StartWithoutIntro };
    static constexpr uint32_t encodeMessage(Message msg, int arg = 0) noexcept
    {
        return static_cast<uint32_t>(msg) | (static_cast<uint32_t>(arg) << 8);
    }
    static constexpr Message decodeMessage(uint32_t raw) noexcept
    {
        return static_cast<Message>(raw & 0xffu);
    }
    static constexpr int decodeArg(uint32_t raw) noexcept
    {
        return static_cast<int>(raw >> 8);
    }

    State state { State::Stopped };
    template<class T, unsigned N>
    using spsc_queue = atomic_queue::AtomicQueue<T, N, T{}, false, false, false, true>;
    spsc_queue<uint32_t, 32> messages;
    /// When to leave the current sequence for the next, and where to start in the
    /// latter, in quarters from their respective beginnings
    struct SequenceEntry {
        double switchTime { 0.0 };
        double startTime { 0.0 };
    };
    SequenceEntry nextSequenceEntry() const;
    /// When the current sequence stops, if it is known already
    double leavingTime() const;
    /// The bar line at the current position, or else the next one
    double upcomingBarLine() const;
    bool stoppingWithoutEnding() const;
    bool enteringFillInState() const;
    bool enteringEndingState() const;
    bool leavingFillInState() const;
    bool playingMainLoop() const;
    /// Going to the next part without a transition or a fill in between
    bool leavingMainLoopState() const;
    const VariedBeat* currentBeat { nullptr };
    double position { 0.0 };
    std::vector<const VariedSequence*> queuedSequences;
    /// Where the current sequence was entered, in quarters from its beginning
    double entryTime { 0.0 };
    NoteQueue notes;
    NoteCallback noteCallback {};
    double secondsPerQuarter { 0.5 };
    double sampleRate { 48e3 };
    std::atomic<float> busyness { 0.0f };
    std::atomic<float> intensity { 0.0f };
    std::atomic<float> tightness { 0.0f };
    /// The hits of the current sequence that came ahead of their written time, up to that time.
    /// When there is no room left, the next ones wait for their written time.
    std::vector<const VariedNote*> earlyHits;
    int fillIndex { 0 }; // The next one to play
    int playedFill { -1 }; // The last one asked for, or -1 for a break
    int partIndex { 0 };
    std::mutex callbackGuard;

    static constexpr size_t maxEarlyHits { 256 };

    int quarterToSamples(double quarterFraction) const noexcept;
    double samplesToQuarter(int samples) const noexcept;

    static constexpr double mergingQuarterFraction { 0.05 };
    // Within a sequence, below the spacing of played flams
    static constexpr double doubleHitQuarterFraction { 0.015 };
    void updateMergingDistances();
    // Changes each time a sequence starts, including when it loops
    unsigned sequencePass { 0 };

    // Closer than this to the next bar, a fill waits for it (in quarters)
    static constexpr double lateFillThreshold { 0.7 };
    // A sequence with an explicit length whose first hit is this late in the bar
    // lets the current one go on until then, up to a margin before that hit
    static constexpr double lateStartThreshold { 0.25 };
    static constexpr double lateStartMargin { 0.05 };
    // For rounding errors only: a larger one would treat a note as still to come
    // when it was played at the very end of the last block
    static constexpr double barLineTolerance { 1e-9 };
};

}
