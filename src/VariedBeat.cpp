#include "VariedBeat.h"
#include "Arrangement.h"
#include "Groove.h"
#include "MathHelpers.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <tuple>
#include <utility>

namespace batteur {

namespace {

// What a tight beat does to the velocities, from 0 to 1. The fills keep most of their shape.
struct Evenness {
    float similar; // Between the hits of a drum at the same place of the beats
    float drum; // Between all the hits of a drum
};
constexpr Evenness loopEvenness { 0.85f, 0.6f };
constexpr Evenness fillEvenness { 0.3f, 0.0f };

/// A hit further than this from the grid is meant to be there, in quarters
constexpr double furthestCorrection { 0.06 };

/// How far a hit goes in a loose beat, in seconds, and how much its velocity changes
struct Looseness {
    double shift;
    float velocity;
};
constexpr Looseness anchor { 0.012, 0.15f };
constexpr Looseness ghost { 0.045, 0.55f };

struct Mean {
    float sum { 0.0f };
    int count { 0 };
    void add(float value) { sum += value; ++count; }
    operator float() const { return sum / static_cast<float>(count); }
};

float accentOf(Drum drum, int place, bool isDownbeat)
{
    const float onGrid = place == 0 ? (isDownbeat ? 1.0f : 0.9f) : (place == offbeat ? 0.45f : 0.25f);
    switch (drum) {
    case Drum::Crash:
        return 1.0f;
    case Drum::Cymbal:
        return 0.65f * onGrid;
    case Drum::PedalHat:
        return 0.3f * onGrid;
    default:
        return onGrid;
    }
}

/// Where a hit is in its beat, for the ones that fall between two slots
constexpr int between { -1 };

/// The last step: how each hit follows the intensity and the tightness
VariedSequence shape(const std::vector<Hit>& hits, const Grid& grid, Evenness evenness)
{
    const auto correctionOf = [&](const Hit& hit) { return grid.playedTimeOf(hit.slot) - hit.note.timestamp; };
    const auto placeOf = [&](const Hit& hit) {
        return grid.isOnSlot(hit.note.timestamp, hit.slot) ? grid.slotInBeat(hit.slot) : between;
    };

    // The hits that the busyness adds are apart, so that they never change the written ones
    using Group = std::tuple<uint8_t, bool, bool>;
    const auto groupOf = [](const Hit& hit) { return Group { hit.note.number, hit.isGhost, hit.busyness > 0.0f }; };
    std::map<std::pair<Group, int>, Mean> similarHits;
    std::map<Group, Mean> drumHits;
    std::map<std::pair<uint8_t, int>, int> writtenAt;
    for (const auto& hit : hits) {
        similarHits[{ groupOf(hit), placeOf(hit) }].add(hit.note.velocity);
        drumHits[groupOf(hit)].add(hit.note.velocity);
        if (hit.busyness <= 0.0f && placeOf(hit) != between)
            ++writtenAt[{ hit.note.number, hit.slot }];
    }

    VariedSequence sequence;
    sequence.reserve(hits.size());
    for (const auto& hit : hits) {
        VariedNote note { hit.note };
        const int place = placeOf(hit);
        const bool isDownbeat = place == 0 && grid.slotInBar(hit.slot) == 0;
        note.busyness = hit.busyness;
        note.fastestSpeed = hit.fastestSpeed;
        note.accent = hit.isGhost && hit.drum != Drum::Crash ? 0.0f : accentOf(hit.drum, place, isDownbeat);

        const float similar = similarHits[{ groupOf(hit), place }];
        const float even = similar + evenness.drum * (drumHits[groupOf(hit)] - similar);
        note.tightVelocity = note.velocity + evenness.similar * (even - note.velocity);
        const double correction = correctionOf(hit);
        const bool isFlam = writtenAt[{ note.number, hit.slot }] > 1;
        note.tightShift = isFlam || std::abs(correction) > furthestCorrection ? 0.0 : correction;
        const double bar = std::floor((note.timestamp + furthestCorrection) / grid.quartersPerBar);
        note.earliest = std::min(note.timestamp, bar * grid.quartersPerBar);

        // The first beat, the backbeat and the kicks on the beats hold the groove
        const auto looseness = hit.isGhost ? ghost
            : place == 0 && !keepsTime(hit.drum) ? anchor
            : Looseness { place == 0 ? 0.024 : 0.038, keepsTime(hit.drum) ? 0.45f : 0.35f };
        note.looseShift = std::min(looseness.shift * grid.bpm / 60.0, VariedNote::mostEarly);
        note.looseVelocity = looseness.velocity;
        sequence.push_back(note);
    }
    return sequence;
}

/// Going up leans on the accents and leaves the ghost notes behind. Going down takes more
/// out of the accents, as a drummer who plays softly has less room for them.
float applyIntensity(float velocity, float accent, float intensity)
{
    if (intensity > 0.0f)
        return std::pow(velocity, 1.0f - intensity * (0.04f + 0.6f * accent * std::sqrt(accent)));

    return velocity * (1.0f + intensity * (0.25f + 0.2f * accent));
}

/// Within [-1, 1], mostly around 0, and the same for the same arguments
float scatter(uint32_t pass, uint32_t place, uint32_t salt)
{
    const uint32_t x = hash(pass, place, salt);
    return static_cast<float>((x & 0xffffu) + (x >> 16)) / 65535.0f - 1.0f;
}

}

Note VariedNote::variation(const Settings& settings, unsigned pass) const
{
    Note note { *this };
    const float tight = settings.tightness;
    double shift { 0.0 };
    if (tight >= 0.0f) {
        shift = tight * tightShift;
        note.velocity += tight * (tightVelocity - velocity);
    } else {
        // The hits that fall together move together for a part
        const auto place = static_cast<uint32_t>(std::lround(timestamp * 12.0));
        const float together = scatter(pass, place, 1000);
        const float alone = scatter(pass, place, 1001u + number);
        shift = -tight * looseShift * 0.5 * (together + alone);
        note.velocity *= 1.0f - tight * looseVelocity * scatter(pass, place, number);
    }
    note.timestamp = std::max(earliest, timestamp + shift);
    note.velocity = applyIntensity(std::min(note.velocity, 1.0f), accent, settings.intensity);

    // Zero would be a note off
    note.velocity = std::max(note.velocity, std::min(velocity, 0.01f));
    return note;
}

Sequence VariedSequence::variation(const Settings& settings, unsigned pass) const
{
    Sequence sequence;
    sequence.bars = bars;
    for (const auto& note : *this) {
        if (note.plays(settings))
            sequence.push_back(note.variation(settings, pass));
    }
    std::stable_sort(sequence.begin(), sequence.end(),
        [](const Note& lhs, const Note& rhs) { return lhs.timestamp < rhs.timestamp; });
    return sequence;
}

VariedBeat::VariedBeat(BeatDescription description)
    : written(std::move(description))
{
    const auto varyLoop = [](const Sequence& loop, const Grid& grid) {
        const auto hits = readHits(loop, grid);
        const auto arranged = arrange(hits, grid);
        auto varied = shape(arranged, grid, loopEvenness);
        varied.bars = loop.bars;
        return varied;
    };
    const auto varyFill = [](const Sequence& fill, const Grid& grid) {
        const auto hits = readHits(fill, grid);
        const auto arranged = arrangeFill(hits, grid);
        auto varied = shape(arranged, grid, fillEvenness);
        varied.bars = fill.bars;
        return varied;
    };
    // The busyness leaves the intro and the ending alone
    const auto varyOnce = [](const Sequence& sequence, const Grid& grid) {
        const auto hits = readHits(sequence, grid);
        auto varied = shape(hits, grid, fillEvenness);
        varied.bars = sequence.bars;
        return varied;
    };

    for (const auto& part : written.parts) {
        const Grid grid { part.mainLoop, written };
        auto& varied = parts.emplace_back();
        varied.loop = varyLoop(part.mainLoop, grid);
        for (const auto& fill : part.fills)
            varied.fills.push_back(varyFill(fill, grid));

        if (part.transition)
            varied.transition = varyFill(*part.transition, grid);
    }

    if (parts.empty())
        return;

    // These go with the first part
    const Grid grid { written.parts.front().mainLoop, written };
    if (written.intro)
        intro = varyOnce(*written.intro, grid);

    if (written.ending)
        ending = varyOnce(*written.ending, grid);

    if (written.breakFill)
        breakFill = varyFill(*written.breakFill, grid);
}

}
