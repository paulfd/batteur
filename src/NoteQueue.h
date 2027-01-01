#pragma once
#include "BeatDescription.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace batteur {

using NoteCallback = std::function<void(int, uint8_t, float)>;

/**
 * @brief The hits that wait for their time, with their releases. All the delays are in
 * samples from the start of the current block.
 *
 * The storage is allocated once. A hit that does not fit is left out as a whole, which takes
 * thousands of them in a block or ringing at once.
 */
class NoteQueue {
public:
    NoteQueue();

    /// Two hits of a drum closer than this sound as one, within a sequence or when another
    /// one takes over
    void setMergingDistances(int withinSequence, int betweenSequences);

    /// Add a hit, unless it sounds as one with another.
    /// @param writtenVelocity without the settings, so that they do not change what is merged
    /// @param sequencePass changes each time a sequence starts
    void add(const Note& note, float writtenVelocity, int delay, int releaseDelay, unsigned sequencePass);

    /// Leave out the hits from there on, but not the releases of the ones before
    void dropHitsFrom(int delay);
    /// Bring the hits that come after this back to it
    void holdHitsAt(int delay);

    /// Send what is due, and go to the next block
    void send(int sampleCount, const NoteCallback& callback);

    /// The next hits are not merged with the ones so far
    void forgetPlayedHits() { playedHits.clear(); }
    void clear();
    bool empty() const { return events.empty() && playedHits.empty(); }

private:
    struct Event {
        int delay;
        int hitDelay; // Also for a release, which goes with its hit
        uint8_t number;
        float velocity; // 0 for a release
    };

    /// The last hit of a drum
    struct PlayedHit {
        int delay;
        uint8_t number;
        float writtenVelocity;
        unsigned sequencePass;
    };

    static constexpr size_t maxEvents { 4096 };
    static constexpr size_t maxDrums { 256 }; // As many as the numbers
    static constexpr float accentMargin { 0.1f };

    std::vector<Event> events;
    std::vector<PlayedHit> playedHits;
    int distanceWithinSequence { 0 };
    int distanceBetweenSequences { 0 };
};

}
