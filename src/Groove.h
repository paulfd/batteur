#pragma once
// How a loop is made: the steps between a BeatDescription and a VariedBeat
#include "BeatDescription.h"
#include <array>
#include <cstdint>
#include <vector>

namespace batteur {

enum class Drum { Kick, Snare, CrossStick, Cymbal, PedalHat, Crash, Other };

Drum drumOf(uint8_t number);
inline bool keepsTime(Drum drum) { return drum == Drum::Cymbal || drum == Drum::PedalHat; }

/// The sixteenth notes or the triplets of a loop, and how far from them it is played
struct Grid {
    Grid(const Sequence& loop, const BeatDescription& beat);

    double bpm;
    double quartersPerBar;
    int bars;
    bool isCompound; // As 6/8
    bool isTernary; // Compound, or played as triplets
    double beatLength; // In quarters
    int slotsPerBeat;
    int slotsPerBar;
    /// The swing: how late each slot of a beat is, in quarters
    std::array<double, 4> feel {};

    int slotCount() const { return bars * slotsPerBar; }
    int beatsPerBar() const { return (slotsPerBar + slotsPerBeat - 1) / slotsPerBeat; }
    double slotSeconds() const { return beatLength / slotsPerBeat * 60.0 / bpm; }
    int slotOf(double timestamp) const;
    int slotInBar(int slot) const { return slot % slotsPerBar; }
    int slotInBeat(int slot) const { return slot % slotsPerBar % slotsPerBeat; }
    double timeOf(int slot) const;
    double playedTimeOf(int slot) const { return timeOf(slot) + feel[static_cast<size_t>(slotInBeat(slot))]; }
};

/// The slot of a beat that swings: the eighth note, or the last note of the triplet
constexpr int offbeat { 2 };

struct Hit {
    Note note;
    Drum drum;
    int slot;
    /// Much quieter than the other hits of the drum, except for what keeps the time
    bool isGhost;
    /// It plays from this busyness up
    float busyness { -1.0f };
};

/// The first step: what each note is
std::vector<Hit> readHits(const Sequence& sequence, const Grid& grid);

/// The second one: from which busyness each hit of a loop plays, along with new hits
std::vector<Hit> arrange(const std::vector<Hit>& loop, const Grid& grid);

}
