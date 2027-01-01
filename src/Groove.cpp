#include "Groove.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace batteur {

Drum drumOf(uint8_t number)
{
    switch (number) {
    case 35: case 36:
        return Drum::Kick;
    case 38: case 39: case 40:
        return Drum::Snare;
    case 37:
        return Drum::CrossStick;
    case 26: case 42: case 46: case 51: case 53: case 59: case 69: case 70: case 82:
        return Drum::Cymbal;
    case 44:
        return Drum::PedalHat;
    case 49: case 52: case 55: case 57:
        return Drum::Crash;
    default:
        return Drum::Other;
    }
}

static bool hasTriplets(const Sequence& loop)
{
    double straightError { 0.0 };
    double ternaryError { 0.0 };
    for (const auto& note : loop) {
        const double fraction = note.timestamp - std::floor(note.timestamp);
        if (fraction < 0.1 || fraction > 0.9)
            continue;

        straightError += std::abs(fraction - std::round(fraction * 4.0) / 4.0);
        ternaryError += std::abs(fraction - std::round(fraction * 3.0) / 3.0);
    }
    return ternaryError < straightError;
}

Grid::Grid(const Sequence& loop, const BeatDescription& beat)
    : bpm(beat.bpm)
    , quartersPerBar(beat.quartersPerBar)
    , bars(static_cast<int>(barCount(loop, beat.quartersPerBar)))
    , isCompound(beat.signature.denom >= 8 && beat.signature.num % 3 == 0)
    , isTernary(isCompound || hasTriplets(loop))
    , beatLength(isCompound ? 12.0 / beat.signature.denom : 1.0)
    , slotsPerBeat(isTernary ? 3 : 4)
    , slotsPerBar(std::max(1, static_cast<int>(std::lround(quartersPerBar / beatLength * slotsPerBeat))))
{
    std::array<double, 4> sums {};
    std::array<int, 4> counts {};
    for (const auto& note : loop) {
        const int slot = slotOf(note.timestamp);
        const auto place = static_cast<size_t>(slotInBeat(slot));
        sums[place] += note.timestamp - timeOf(slot);
        ++counts[place];
    }
    const auto lateness = [&](size_t place, double fallback) {
        return counts[place] > 0 ? sums[place] / counts[place] : fallback;
    };
    feel[0] = lateness(0, 0.0);
    feel[offbeat] = lateness(offbeat, 0.0);
    const double between = (feel[0] + feel[offbeat]) / 2.0;
    feel[1] = lateness(1, between);
    feel[3] = lateness(3, between);
}

int Grid::slotOf(double timestamp) const
{
    const int bar = static_cast<int>(timestamp / quartersPerBar);
    const double inBar = timestamp - bar * quartersPerBar;
    return bar * slotsPerBar + static_cast<int>(std::lround(inBar / beatLength * slotsPerBeat));
}

double Grid::timeOf(int slot) const
{
    return slot / slotsPerBar * quartersPerBar + slotInBar(slot) * beatLength / slotsPerBeat;
}

bool Grid::isOnSlot(double timestamp, int slot) const
{
    return std::abs(timestamp - playedTimeOf(slot)) < 0.4 * beatLength / slotsPerBeat;
}

std::vector<Hit> readHits(const Sequence& sequence, const Grid& grid)
{
    constexpr float ghostVelocityRatio { 0.6f };
    std::map<uint8_t, float> loudest;
    for (const auto& note : sequence)
        loudest[note.number] = std::max(loudest[note.number], note.velocity);

    std::vector<Hit> hits;
    hits.reserve(sequence.size());
    for (const auto& note : sequence) {
        const auto drum = drumOf(note.number);
        const bool isGhost = !keepsTime(drum) && note.velocity < ghostVelocityRatio * loudest[note.number];
        hits.push_back({ note, drum, grid.slotOf(note.timestamp), isGhost });
    }

    return hits;
}

}
