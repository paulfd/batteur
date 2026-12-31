// What the busyness takes out of a loop, and what it adds to it
#include "Arrangement.h"
#include "MathHelpers.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>

namespace batteur {

namespace {

constexpr uint8_t closedHat { 42 };
constexpr uint8_t openHat { 46 };
constexpr uint8_t pedalHat { 44 };
constexpr uint8_t crossStick { 37 };
constexpr uint8_t handClap { 39 };

bool isRide(uint8_t number) { return number == 51 || number == 53 || number == 59; }
bool isSnareLike(const Hit& hit) { return hit.drum == Drum::Snare || hit.drum == Drum::CrossStick; }
bool isBackbeat(const Hit& hit) { return isSnareLike(hit) && !hit.isGhost; }

/// The busyness at which a group of hits changes, from its first hit to its last. The groups
/// overlap, so that the kit changes as a whole. Only the order of the hits matters in the
/// end, as spaceOut() then puts them at regular intervals.
struct Range {
    float first;
    float last;

    float at(size_t index, size_t count) const
    {
        return count <= 1 ? first : first + (last - first) * static_cast<float>(index) / static_cast<float>(count - 1);
    }
};

// Going down
constexpr Range ghostsLeave { -0.08f, -0.35f };
constexpr Range firstFineCymbalsLeave { -0.15f, -0.28f };
constexpr Range lastFineCymbalsLeave { -0.32f, -0.45f };
constexpr Range fineKicksLeave { -0.2f, -0.5f };
constexpr Range othersLeave { -0.3f, -0.7f };
constexpr Range kicksLeave { -0.45f, -0.75f };
constexpr Range offbeatSnaresLeave { -0.5f, -0.8f };
constexpr Range cymbalsLeave { -0.5f, -0.85f };
constexpr Range pedalHatsLeave { -0.65f, -0.9f };
constexpr Range openHatsLeave { -0.85f, -0.95f };
constexpr Range beatKicksLeave { -0.85f, -0.95f };

// Going up
constexpr Range ghostsCome { 0.1f, 0.9f };
constexpr Range crossSticksCome { 0.5f, 1.0f };
constexpr Range kicksCome { 0.2f, 1.0f };
constexpr Range cymbalsCome { 0.2f, 0.7f };
constexpr Range firstFineCymbalsCome { 0.3f, 0.65f };
constexpr Range lastFineCymbalsCome { 0.68f, 0.95f };
constexpr Range pedalHatsCome { 0.5f, 0.8f };

// Once spaced out. The first step is right past the middle of the slider.
constexpr Range steps { 0.09f, 0.95f };

constexpr double ghostsPerBeat { 1.0 };
constexpr double crossSticksPerBeat { 0.5 };
constexpr double kicksPerBeat { 0.75 };

// The shortest time between two hits of a same limb, in seconds
constexpr double fastestHand { 0.125 };
constexpr double fastestRide { 0.15 };
constexpr double fastestGhost { 0.09 };
constexpr double fastestFoot { 0.12 };

constexpr double addedDuration { 0.125 };
constexpr double timingSpread { 0.004 }; // In seconds
constexpr float velocitySpread { 0.08f };

/// Within [-1, 1], and always the same for the same hit
double jitter(int slot, int number, uint32_t salt)
{
    return hash(static_cast<uint32_t>(slot), static_cast<uint32_t>(number), salt) / 2147483647.5 - 1.0;
}

class Arranger {
public:
    Arranger(const std::vector<Hit>& loop, const Grid& grid)
        : loop(loop)
        , grid(grid)
        , hits(loop)
    {
        for (const auto& hit : loop) {
            bySlot[hit.slot % grid.slotCount()].push_back(&hit);
            if (isSnareLike(hit))
                loudestSnare = std::max(loudestSnare, hit.note.velocity);
        }
    }

    std::vector<Hit> arrange()
    {
        thin();
        addGhosts();
        addKicks();
        addCymbals();
        addPedalHats();
        spaceOut(1.0f);
        spaceOut(-1.0f);
        std::stable_sort(hits.begin(), hits.end(),
            [](const Hit& lhs, const Hit& rhs) { return lhs.note.timestamp < rhs.note.timestamp; });
        return std::move(hits);
    }

private:
    // What the loop holds

    template <class Predicate>
    bool has(int slot, Predicate&& predicate) const
    {
        // The loop repeats
        const auto found = bySlot.find((slot + grid.slotCount()) % grid.slotCount());
        return found != bySlot.end()
            && std::any_of(found->second.begin(), found->second.end(), [&](const Hit* hit) { return predicate(*hit); });
    }

    bool hasDrum(int slot, Drum drum) const
    {
        return has(slot, [drum](const Hit& hit) { return hit.drum == drum; });
    }

    bool hasBackbeat(int slot) const
    {
        return has(slot, isBackbeat);
    }

    template <class Predicate>
    int count(Predicate&& predicate) const
    {
        return static_cast<int>(std::count_if(loop.begin(), loop.end(), predicate));
    }

    template <class Predicate>
    float meanVelocity(Predicate&& predicate, float fallback) const
    {
        float sum { 0.0f };
        int total { 0 };
        for (const auto& hit : loop) {
            if (predicate(hit)) {
                sum += hit.note.velocity;
                ++total;
            }
        }
        return total > 0 ? sum / static_cast<float>(total) : fallback;
    }

    const Hit* find(Drum drum) const
    {
        const auto found = std::find_if(loop.begin(), loop.end(), [drum](const Hit& hit) { return hit.drum == drum; });
        return found != loop.end() ? &*found : nullptr;
    }

    /// In which order the beats of a bar get more hits: the ones before the first beat and
    /// the middle of the bar first, so that the pattern is balanced halfway
    size_t beatRank(int slot) const
    {
        const int toBarEnd = grid.beatsPerBar() - 1 - grid.slotInBar(slot) / grid.slotsPerBeat;
        return static_cast<size_t>(toBarEnd % 2 == 0 ? toBarEnd / 2 : (grid.beatsPerBar() + 1) / 2 + toBarEnd / 2);
    }

    size_t beatCount() const { return static_cast<size_t>(grid.beatsPerBar()); }
    float comesAt(Range range, int slot) const { return range.at(beatRank(slot), beatCount()); }
    float leavesAt(Range range, int slot) const { return range.at(beatCount() - 1 - beatRank(slot), beatCount()); }

    // Going down

    /// Take the ornaments out first, down to the pulse
    void thin()
    {
        // The pulse stays: offbeat hats as in ska, a train beat on the snare, or a kick
        // on all the beats as in disco
        const auto countAt = [this](int place, auto&& predicate) {
            return count([&](const Hit& hit) { return grid.slotInBeat(hit.slot) == place && predicate(hit); });
        };
        const auto isCymbal = [](const Hit& hit) { return hit.drum == Drum::Cymbal; };
        const auto isKick = [](const Hit& hit) { return hit.drum == Drum::Kick; };
        const double beats = grid.slotCount() / static_cast<double>(grid.slotsPerBeat);
        const bool keepsCymbalOffbeats = countAt(offbeat, isCymbal) > std::max(0.5 * beats, 1.5 * countAt(0, isCymbal));
        const bool keepsSnareOffbeats = countAt(offbeat, isBackbeat) > std::max(0.5 * beats, 1.5 * countAt(0, isBackbeat));
        const bool keepsKicks = countAt(0, isKick) > 0.75 * beats;

        // In these groups, the hits at the same place of the bar leave together, the quietest
        // ones first
        std::vector<Hit*> ghosts, fineKicks, offbeatKicks, beatKicks, offbeatSnares, others;

        for (auto& hit : hits) {
            const int slot = grid.slotInBar(hit.slot);
            const int place = grid.slotInBeat(hit.slot);
            const bool isFine = place != 0 && place != offbeat;
            switch (hit.drum) {
            case Drum::Cymbal:
                if (isFine)
                    hit.busyness = leavesAt(place == 1 ? firstFineCymbalsLeave : lastFineCymbalsLeave, slot);
                else if (place != 0 && !keepsCymbalOffbeats)
                    hit.busyness = leavesAt(hit.note.number == openHat ? openHatsLeave : cymbalsLeave, slot);
                break;
            case Drum::PedalHat:
                hit.busyness = leavesAt(pedalHatsLeave, slot);
                break;
            case Drum::Kick:
                if (isFine)
                    fineKicks.push_back(&hit);
                else if (place != 0)
                    offbeatKicks.push_back(&hit);
                else if (slot != 0 && slot * 2 != grid.slotsPerBar && !keepsKicks)
                    beatKicks.push_back(&hit);
                break;
            case Drum::Snare:
            case Drum::CrossStick:
                if (hit.isGhost)
                    ghosts.push_back(&hit);
                else if (place != 0 && !(place == offbeat && keepsSnareOffbeats))
                    offbeatSnares.push_back(&hit);
                break;
            case Drum::Other:
                if (place != 0)
                    others.push_back(&hit);
                break;
            case Drum::Crash:
                break;
            }
        }

        leaveInOrder(ghosts, ghostsLeave);
        leaveInOrder(fineKicks, fineKicksLeave);
        leaveInOrder(offbeatKicks, kicksLeave);
        leaveInOrder(beatKicks, beatKicksLeave);
        leaveInOrder(offbeatSnares, offbeatSnaresLeave);
        leaveInOrder(others, othersLeave);
        keepEnough(static_cast<size_t>(std::ceil(beats)));
    }

    void leaveInOrder(const std::vector<Hit*>& group, Range range) const
    {
        using Place = std::pair<int, uint8_t>;
        const auto placeOf = [this](const Hit& hit) { return Place { grid.slotInBar(hit.slot), hit.note.number }; };
        std::map<Place, float> loudest;
        for (const auto* hit : group)
            loudest[placeOf(*hit)] = std::max(loudest[placeOf(*hit)], hit->note.velocity);

        std::vector<std::pair<float, Place>> order;
        for (const auto& [place, velocity] : loudest)
            order.push_back({ velocity, place });

        std::sort(order.begin(), order.end());
        std::map<Place, float> leavesAt;
        for (size_t i = 0; i < order.size(); ++i)
            leavesAt[order[i].second] = range.at(i, order.size());

        for (auto* hit : group)
            hit->busyness = leavesAt[placeOf(*hit)];
    }

    /// Some beats have little of a pulse, such as on percussions or with brushes: what
    /// would leave last stays, for about a hit per beat
    void keepEnough(size_t count)
    {
        std::vector<float> order;
        for (const auto& hit : hits)
            order.push_back(hit.busyness);

        std::sort(order.begin(), order.end());
        const float last = order[std::min(count, order.size()) - 1];
        for (auto& hit : hits) {
            if (hit.busyness <= last)
                hit.busyness = -1.0f;
        }
    }

    // Going up

    /// Play a bit around the given time, but never past the end of the loop
    void addAt(double timestamp, int slot, uint8_t number, float velocity, float busyness)
    {
        timestamp = std::max(0.0, timestamp + jitter(slot, number, 1) * timingSpread * grid.bpm / 60.0);
        if (timestamp >= grid.bars * grid.quartersPerBar - 0.01)
            return;

        velocity *= 1.0f + velocitySpread * static_cast<float>(jitter(slot, number, 2));
        const Note note { timestamp, addedDuration, number, std::clamp(velocity, 0.05f, 1.0f) };
        const auto drum = drumOf(number);
        const bool isGhost = drum == Drum::Snare || drum == Drum::CrossStick;
        hits.push_back({ note, drum, slot, isGhost, busyness });
    }

    void add(int slot, uint8_t number, float velocity, float busyness)
    {
        addAt(grid.playedTimeOf(slot), slot, number, velocity, busyness);
    }

    struct Candidate {
        int slot;
        double score;
    };

    /// Add the best candidates, one after the other as the busyness goes up
    void addBest(std::vector<Candidate> candidates, double perBeat, Range range, uint8_t number, float velocity)
    {
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& lhs, const Candidate& rhs) {
            return lhs.score != rhs.score ? lhs.score > rhs.score : lhs.slot < rhs.slot;
        });
        const double beats = grid.bars * grid.quartersPerBar / grid.beatLength;
        const size_t count = std::min(candidates.size(), static_cast<size_t>(std::ceil(perBeat * beats)));
        for (size_t i = 0; i < count; ++i)
            add(candidates[i].slot, number, velocity, range.at(i, count));
    }

    /// Quiet hits around the backbeat. A cross-stick has softer ones, but not as many.
    void addGhosts()
    {
        if (loudestSnare <= 0.0f || grid.slotSeconds() < fastestGhost)
            return;

        std::vector<Candidate> candidates;
        for (int slot = 0; slot < grid.slotCount(); ++slot) {
            const int place = grid.slotInBeat(slot);
            if (place == 0 || place == offbeat)
                continue;

            if (hasDrum(slot, Drum::Snare) || hasDrum(slot, Drum::CrossStick) || hasDrum(slot, Drum::Kick))
                continue;

            // The hand needs time to get ready for the backbeat
            if (hasBackbeat(slot + 1))
                continue;

            int sinceBackbeat { 1 };
            while (sinceBackbeat < grid.slotsPerBar && !hasBackbeat(slot - sinceBackbeat))
                ++sinceBackbeat;

            double score { 0.3 };
            if (sinceBackbeat == (grid.isTernary ? 1 : 3))
                score = 1.0;
            else if (sinceBackbeat == (grid.isTernary ? 4 : 5))
                score = 0.8;
            else if (sinceBackbeat == 1)
                score = 0.5;

            // Not the same ones in each bar
            candidates.push_back({ slot, score + 0.25 * jitter(slot, 38, 3) });
        }

        // Not on a hand clap
        const auto snare = std::find_if(loop.begin(), loop.end(),
            [](const Hit& hit) { return hit.drum == Drum::Snare && hit.note.number != handClap; });
        if (snare != loop.end()) {
            const float mean = meanVelocity([](const Hit& hit) { return hit.drum == Drum::Snare && hit.isGhost; }, 0.35f * loudestSnare);
            addBest(std::move(candidates), ghostsPerBeat, ghostsCome, snare->note.number, std::min(mean, 0.4f * loudestSnare));
        } else if (find(Drum::CrossStick)) {
            addBest(std::move(candidates), crossSticksPerBeat, crossSticksCome, crossStick, 0.5f * loudestSnare);
        }
    }

    /// Kicks that lead to the ones of the beat, or answer them
    void addKicks()
    {
        const auto* kick = find(Drum::Kick);
        if (!kick)
            return;

        std::vector<Candidate> candidates;
        for (int slot = 0; slot < grid.slotCount(); ++slot) {
            const int place = grid.slotInBeat(slot);
            const bool isFine = place != offbeat;
            if (place == 0 || (isFine && (grid.isTernary || place != 3)) || hasDrum(slot, Drum::Kick) || hasBackbeat(slot))
                continue;

            // At a fast tempo, a fine one could also follow one that is added on the offbeat
            const bool isClose = isFine || hasDrum(slot - 1, Drum::Kick) || hasDrum(slot + 1, Drum::Kick);
            if (isClose && grid.slotSeconds() < fastestFoot)
                continue;

            const int nextBeat = slot + grid.slotsPerBeat - place;
            double score { 0.0 };
            if (hasDrum(nextBeat, Drum::Kick) && !hasBackbeat(nextBeat))
                score = isFine ? 0.8 : 1.0;
            else if (hasDrum(slot - place, Drum::Kick))
                score = isFine ? 0.3 : 0.5;
            else
                continue;

            candidates.push_back({ slot, score + 0.1 * jitter(slot, 36, 3) });
        }
        const float mean = meanVelocity([](const Hit& hit) { return hit.drum == Drum::Kick; }, 0.7f);
        addBest(std::move(candidates), kicksPerBeat, kicksCome, kick->note.number, 0.85f * mean);
    }

    /// The hat or the ride goes to the next subdivision, if a hand can play it
    void addCymbals()
    {
        std::map<uint8_t, int> counts;
        for (const auto& hit : loop) {
            if (hit.drum == Drum::Cymbal && hit.note.number != openHat)
                ++counts[hit.note.number];
        }
        if (counts.empty())
            return;

        const auto steady = std::max_element(counts.begin(), counts.end(),
            [](const auto& lhs, const auto& rhs) { return lhs.second < rhs.second; })->first;
        const float velocity = 0.75f * meanVelocity([steady](const Hit& hit) { return hit.note.number == steady; }, 0.5f);
        const auto fill = [&](int place, Range range, size_t mostBeats) {
            for (int slot = place; slot < grid.slotCount(); ++slot) {
                if (grid.slotInBeat(slot) != place || beatRank(slot) >= mostBeats || hasDrum(slot, Drum::Cymbal))
                    continue;

                // An open hat rings
                if (has(slot - 1, [](const Hit& hit) { return hit.note.number == openHat; }))
                    continue;

                add(slot, steady, velocity, comesAt(range, slot));
            }
        };

        const double beats = grid.bars * grid.quartersPerBar / grid.beatLength;
        const auto isRegularAt = [&](int place) {
            const int total = count([&](const Hit& hit) { return hit.drum == Drum::Cymbal && grid.slotInBeat(hit.slot) == place; });
            return total >= 0.6 * beats;
        };
        const double fastest = isRide(steady) ? fastestRide : fastestHand;
        if (!isRegularAt(offbeat)) {
            fill(offbeat, cymbalsCome, beatCount());
        } else if (grid.slotSeconds() >= fastest && grid.isTernary) {
            // The ride keeps its swing
            if (!isRide(steady))
                fill(1, lastFineCymbalsCome, beatCount());
        } else if (grid.slotSeconds() >= fastest) {
            fill(3, firstFineCymbalsCome, beatCount());
            fill(1, lastFineCymbalsCome, beatCount());
        } else if (grid.slotSeconds() >= fastestGhost && !grid.isTernary) {
            // Too fast to go on, but not for a skip note here and there
            fill(3, lastFineCymbalsCome, (beatCount() + 1) / 2);
        }

        // Once it has the eighth notes
        if (grid.isCompound && isRegularAt(1) && isRegularAt(offbeat) && grid.slotSeconds() / 2.0 >= fastest)
            addSixteenths(steady, velocity);
    }

    /// Between the eighth notes of a compound signature, such as 6/8
    void addSixteenths(uint8_t steady, float velocity)
    {
        for (int slot = 0; slot < grid.slotCount(); ++slot) {
            const double timestamp = grid.timeOf(slot) + grid.beatLength / grid.slotsPerBeat / 2.0;
            const bool isTaken = std::any_of(loop.begin(), loop.end(), [&](const Hit& hit) {
                return hit.drum == Drum::Cymbal && std::abs(hit.note.timestamp - timestamp) < 0.1;
            });
            if (isTaken)
                continue;

            // The ones that lead to a beat first
            const int place = grid.slotInBeat(slot);
            const Range range = place == grid.slotsPerBeat - 1 ? firstFineCymbalsCome : lastFineCymbalsCome;
            addAt(timestamp, slot, steady, velocity, comesAt(range, slot) + 0.01f * static_cast<float>(place));
        }
    }

    /// The foot keeps the time under a ride
    void addPedalHats()
    {
        const int rides = count([](const Hit& hit) { return isRide(hit.note.number); });
        const int hats = count([](const Hit& hit) { return hit.note.number == closedHat || hit.note.number == openHat; });
        if (rides == 0 || hats > 0)
            return;

        const float velocity = 0.8f * meanVelocity([](const Hit& hit) { return hit.drum == Drum::PedalHat; }, 0.45f);
        for (int slot = 0; slot < grid.slotCount(); ++slot) {
            if (grid.slotInBeat(slot) == 0 && !hasDrum(slot, Drum::PedalHat))
                add(slot, pedalHat, velocity, comesAt(pedalHatsCome, slot));
        }
    }

    // Both ways

    /// Space the steps so that moving the slider by the same amount always changes about
    /// as many hits. There is no part of the range where nothing happens.
    void spaceOut(float side)
    {
        // Drums that change at the same time do so one after the other, and so do the bars
        // of a pair: the second one is the busier of the two
        using Step = std::tuple<float, uint8_t, bool>;
        std::map<Step, std::vector<Hit*>> order;
        for (auto& hit : hits) {
            const float distance = side * hit.busyness;
            if (distance <= 0.0f || hit.busyness <= -1.0f)
                continue;

            const bool isSecond = hit.slot / grid.slotsPerBar % 2 == 1;
            order[{ distance, hit.note.number, isSecond != (side > 0.0f) }].push_back(&hit);
        }
        if (order.empty())
            return;

        size_t total { 0 };
        for (const auto& [step, group] : order)
            total += group.size();

        const size_t beforeLast = total - order.rbegin()->second.size();
        size_t before { 0 };
        for (const auto& [step, group] : order) {
            const float ratio = beforeLast > 0 ? static_cast<float>(before) / static_cast<float>(beforeLast) : 0.5f;
            for (auto* hit : group)
                hit->busyness = side * (steps.first + (steps.last - steps.first) * ratio);

            before += group.size();
        }
    }

    const std::vector<Hit>& loop;
    const Grid& grid;
    std::vector<Hit> hits; // Of the loop first, then the added ones
    std::map<int, std::vector<const Hit*>> bySlot;
    float loudestSnare { 0.0f };
};

}

std::vector<Hit> arrange(const std::vector<Hit>& loop, const Grid& grid)
{
    return loop.empty() ? loop : Arranger { loop, grid }.arrange();
}

}
