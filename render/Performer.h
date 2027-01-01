#pragma once

#include "BeatDescription.h"

#include <cstdint>
#include <string>
#include <vector>

namespace batteur_render {

struct PerformanceOptions {
    double sampleRate { 48000.0 };
    /// In beats per minute; 0 for the tempo of the beat
    double tempo { 0.0 };
    /// The knobs of the player, from -1 to 1
    float busyness { 0.0f };
    float intensity { 0.0f };
    float tightness { 0.0f };
    /// The ending comes once all the parts were played and this much time went by
    double minimumSeconds { 60.0 };
    /// Two performances with the same seed are identical
    unsigned seed { 1 };
};

/// Times are in samples, from the first note of the performance
struct PerformedNote {
    int64_t time;
    uint8_t number;
    float velocity; // 0 for a note off
};

struct Cue {
    int64_t time;
    std::string name;
};

struct Performance {
    std::vector<PerformedNote> notes;
    std::vector<Cue> cues; // What is played when: parts, fills, ending...
};

/**
 * @brief Plays a beat the way somebody at the pedal would: the intro, each part
 * in turn with fills between its phrases and a transition to the next, accents
 * when landing back on a groove, the break if there is one, and the ending.
 *
 * All of it goes through batteur::Player, so what is heard is what the library
 * does with these commands.
 */
Performance perform(const batteur::BeatDescription& beat, const PerformanceOptions& options);

}
