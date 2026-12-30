#include "Variations.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace batteur {

namespace {

enum class Role { Kick, Snare, CrossStick, Cymbal, PedalHat, Crash, Other };

constexpr uint8_t crossStick { 37 };
constexpr uint8_t openHat { 46 };

Role roleOf(uint8_t number)
{
    switch (number) {
    case 35: case 36:
        return Role::Kick;
    case 38: case 39: case 40:
        return Role::Snare;
    case crossStick:
        return Role::CrossStick;
    case 42: case openHat: case 51: case 53: case 59: case 69: case 70: case 82:
        return Role::Cymbal;
    case 44:
        return Role::PedalHat;
    case 49: case 52: case 55: case 57:
        return Role::Crash;
    default:
        return Role::Other;
    }
}

bool isRide(uint8_t number) { return number == 51 || number == 53 || number == 59; }
bool isSnareLike(Role role) { return role == Role::Snare || role == Role::CrossStick; }

/// Where a group of hits changes, from the first one to the last. This only gives the
/// order between the groups: evenOut() then spaces the steps.
struct Range {
    float first;
    float last;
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
constexpr Range kicksCome { 0.2f, 1.0f };
constexpr Range cymbalsCome { 0.2f, 0.7f };
constexpr Range firstFineCymbalsCome { 0.3f, 0.65f };
constexpr Range lastFineCymbalsCome { 0.68f, 0.95f };
constexpr Range pedalHatsCome { 0.5f, 0.8f };

// The steps, once evened out. The first one is right past the middle of the pad.
constexpr float firstStep { 0.09f };
constexpr float lastStep { 0.95f };

constexpr double ghostsPerBeat { 1.0 };
constexpr double kicksPerBeat { 0.75 };

// The shortest time between two hits of a same limb, in seconds
constexpr double fastestHand { 0.125 };
constexpr double fastestRide { 0.15 };
constexpr double fastestGhost { 0.09 };
constexpr double fastestFoot { 0.12 };

constexpr float ghostVelocityRatio { 0.7f }; // Below this one, compared to the backbeat
constexpr double addedDuration { 0.125 };
constexpr double timingSpread { 0.004 }; // In seconds
constexpr float velocitySpread { 0.08f };

// The timing: a hit further than this from the grid is meant to be there
constexpr double furthestCorrection { 0.06 };
constexpr double longestLead { 0.12 };
// How much of the difference between similar hits goes away when a beat is tight. The
// fills keep most of their shape.
constexpr float loopEvenness { 0.85f };
constexpr float fillEvenness { 0.3f };
// How much of the difference between the places in the beat goes away too. The beats are
// close to the grid as written, so that this is most of what a tight beat sounds like.
constexpr float loopFlatness { 0.6f };
constexpr float fillFlatness { 0.0f };

/// The same number within [-1, 1] for the same hit each time a beat loads
double scatter(int slot, int number, unsigned salt)
{
    uint32_t x = static_cast<uint32_t>(slot) * 0x9e3779b1u ^ static_cast<uint32_t>(number) * 0x85ebca6bu ^ salt * 0xc2b2ae35u;
    x = (x ^ (x >> 15)) * 0x2c1b3c6du;
    x = (x ^ (x >> 12)) * 0x297a2d39u;
    x ^= x >> 15;
    return x / 2147483647.5 - 1.0;
}

float spread(Range range, size_t index, size_t count)
{
    if (count <= 1)
        return range.first;

    return range.first + (range.last - range.first) * static_cast<float>(index) / static_cast<float>(count - 1);
}

/// The loop, laid out on the grid of its beats: sixteenth notes or triplets
class Groove {
public:
    Groove(const Sequence& loop, const BeatDescription& beat)
        : loop(loop)
        , quartersPerBar(beat.quartersPerBar)
        , bpm(beat.bpm)
        , bars(static_cast<int>(barCount(loop, beat.quartersPerBar)))
    {
        isCompound = beat.signature.denom >= 8 && beat.signature.num % 3 == 0;
        beatLength = isCompound ? 12.0 / beat.signature.denom : 1.0;
        isTernary = isCompound || hasTriplets();
        division = isTernary ? 3 : 4;
        slotsPerBar = std::max(1, static_cast<int>(std::lround(quartersPerBar / beatLength * division)));
        slotSeconds = beatLength / division * 60.0 / bpm;
        for (const auto& note : loop) {
            slots.push_back(slotOf(note.timestamp));
            hits[slots.back()].push_back(&note);
        }
        measureFeel();
    }

    /// Prepare what the intensity and the tightness do to a sequence that goes with the loop
    void describe(Sequence& sequence, float evenness, float flatness) const
    {
        // Velocities of the similar hits: same drum, place in the beat, and ghost notes apart
        using Kind = std::tuple<uint8_t, int, bool>;
        std::map<uint8_t, float> loudest;
        for (const auto& note : sequence)
            loudest[note.number] = std::max(loudest[note.number], note.velocity);

        const auto isTimekeeper = [](const Note& note) {
            const auto role = roleOf(note.number);
            return role == Role::Cymbal || role == Role::PedalHat;
        };
        const auto isQuiet = [&](const Note& note) {
            return !isTimekeeper(note) && note.velocity < 0.6f * loudest[note.number];
        };
        std::map<Kind, std::pair<float, int>> kinds;
        std::map<std::pair<uint8_t, bool>, std::pair<float, int>> drums;
        std::map<std::pair<int, uint8_t>, int> hitsAt; // Flams have several
        for (const auto& note : sequence) {
            const int slot = slotOf(note.timestamp);
            auto& [sum, count] = kinds[{ note.number, inBeat(slot), isQuiet(note) }];
            sum += note.velocity;
            ++count;
            auto& [drumSum, drumCount] = drums[{ note.number, isQuiet(note) }];
            drumSum += note.velocity;
            ++drumCount;
            ++hitsAt[{ slot, note.number }];
        }

        for (auto& note : sequence) {
            const int slot = slotOf(note.timestamp);
            const int place = inBeat(slot);
            const auto role = roleOf(note.number);
            const bool isDownbeat = slot % slotsPerBar == 0;
            const auto& [sum, count] = kinds[{ note.number, place, isQuiet(note) }];
            const auto& [drumSum, drumCount] = drums[{ note.number, isQuiet(note) }];
            const float similar = sum / static_cast<float>(count);
            const float even = similar + flatness * (drumSum / static_cast<float>(drumCount) - similar);
            note.evenVelocity = note.velocity + evenness * (even - note.velocity);

            // The first beat, the backbeat and the kicks on the beats hold the groove
            const bool isAnchor = place == 0 && !isTimekeeper(note) && !isQuiet(note);
            note.accent = accentOf(role, place, isDownbeat, isQuiet(note));
            if (isAnchor) {
                note.timingScatter = 0.012;
                note.velocityScatter = 0.15f;
            } else if (isQuiet(note)) {
                note.timingScatter = 0.045;
                note.velocityScatter = 0.55f;
            } else {
                note.timingScatter = place == 0 ? 0.024 : 0.038;
                note.velocityScatter = isTimekeeper(note) ? 0.45f : 0.35f;
            }
            // As late as it can be early
            note.timingScatter = std::min(note.timingScatter, longestLead * 60.0 / bpm);

            const double target = gridTime(slot) + feel[static_cast<size_t>(place)];
            const double correction = target - note.timestamp;
            const bool canMove = std::abs(correction) <= furthestCorrection && hitsAt[{ slot, note.number }] == 1;
            note.correction = canMove ? correction : 0.0;

            // Nothing comes ahead of a bar line, where the sequences follow each other
            if (isDownbeat) {
                note.correction = std::max(0.0, note.correction);
                note.lead = 0.0;
            } else {
                note.lead = std::clamp(std::max(-note.correction, note.timingScatter * bpm / 60.0), 0.0, longestLead);
            }
            note.lead = std::min(note.lead, note.timestamp);
        }

        double earliest { std::numeric_limits<double>::infinity() };
        for (auto note = sequence.rbegin(); note != sequence.rend(); ++note) {
            earliest = std::min(earliest, note->timestamp - note->lead);
            note->lead = note->timestamp - earliest;
        }
    }

    Sequence vary()
    {
        Sequence varied { loop };
        thin(varied);
        addGhosts(varied);
        addKicks(varied);
        addCymbals(varied);
        addPedalHats(varied);
        evenOut(varied, 1.0f);
        evenOut(varied, -1.0f);
        std::stable_sort(varied.begin(), varied.end(),
            [](const Note& lhs, const Note& rhs) { return lhs.timestamp < rhs.timestamp; });
        return varied;
    }

private:
    struct Candidate {
        int slot;
        double score;
    };

    static float accentOf(Role role, int place, bool isDownbeat, bool isQuiet)
    {
        if (role == Role::Crash)
            return 1.0f;

        if (isQuiet)
            return 0.0f;

        const float onGrid = place == 0 ? (isDownbeat ? 1.0f : 0.9f) : (place == 2 ? 0.45f : 0.25f);
        if (role == Role::PedalHat)
            return 0.3f * onGrid;

        return role == Role::Cymbal ? 0.65f * onGrid : onGrid;
    }

    bool hasTriplets() const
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

    int slotOf(double timestamp) const
    {
        const int bar = static_cast<int>(timestamp / quartersPerBar);
        const double inBar = timestamp - bar * quartersPerBar;
        return bar * slotsPerBar + static_cast<int>(std::lround(inBar / beatLength * division));
    }

    double gridTime(int slot) const
    {
        return slot / slotsPerBar * quartersPerBar + slot % slotsPerBar * beatLength / division;
    }

    int totalSlots() const { return bars * slotsPerBar; }
    int inBeat(int slot) const { return slot % slotsPerBar % division; }
    /// The offbeat that swings: the eighth note, or the last note of the triplet
    int offbeat() const { return 2; }

    /// How far from the grid the beat is played, for each place in a beat
    void measureFeel()
    {
        std::array<double, 4> sums {};
        std::array<int, 4> counts {};
        for (size_t i = 0; i < loop.size(); ++i) {
            const auto place = static_cast<size_t>(inBeat(slots[i]));
            sums[place] += loop[i].timestamp - gridTime(slots[i]);
            ++counts[place];
        }
        const auto measure = [&](size_t place, double fallback) {
            feel[place] = counts[place] > 0 ? sums[place] / counts[place] : fallback;
        };
        measure(0, 0.0);
        measure(2, 0.0);
        // In between the offbeat and the beats around it
        measure(1, (feel[0] + feel[2]) / 2.0);
        measure(3, (feel[0] + feel[2]) / 2.0);
    }

    template <class Predicate>
    bool has(int slot, Predicate&& predicate) const
    {
        // The loop repeats
        const auto found = hits.find((slot + totalSlots()) % totalSlots());
        return found != hits.end()
            && std::any_of(found->second.begin(), found->second.end(), [&](const Note* note) { return predicate(*note); });
    }

    bool hasRole(int slot, Role role) const
    {
        return has(slot, [role](const Note& note) { return roleOf(note.number) == role; });
    }

    /// Number of hits at the same place in the beats, whatever the beat
    template <class Predicate>
    int countAt(int place, Predicate&& predicate) const
    {
        int count { 0 };
        for (size_t i = 0; i < loop.size(); ++i)
            count += inBeat(slots[i]) == place && predicate(loop[i]) ? 1 : 0;

        return count;
    }

    bool hasBackbeat(int slot) const
    {
        return has(slot, [this](const Note& note) { return isSnareLike(roleOf(note.number)) && !isGhost(note); });
    }

    template <class Predicate>
    float meanVelocity(Predicate&& predicate, float fallback) const
    {
        float sum { 0.0f };
        int count { 0 };
        for (const auto& note : loop) {
            if (predicate(note)) {
                sum += note.velocity;
                ++count;
            }
        }
        return count > 0 ? sum / static_cast<float>(count) : fallback;
    }

    float loudestSnare() const
    {
        float loudest { 0.0f };
        for (const auto& note : loop) {
            if (isSnareLike(roleOf(note.number)))
                loudest = std::max(loudest, note.velocity);
        }
        return loudest;
    }

    bool isGhost(const Note& note) const
    {
        return roleOf(note.number) == Role::Snare && note.velocity < ghostVelocityRatio * loudestSnare();
    }

    /// In which order the beats of a bar get more hits: the ones before the first beat and
    /// the middle of the bar first, so that the pattern is balanced halfway
    size_t beatRank(int slot) const
    {
        const int beatsPerBar = (slotsPerBar + division - 1) / division;
        const int toBarEnd = beatsPerBar - 1 - slot % slotsPerBar / division;
        return static_cast<size_t>(toBarEnd % 2 == 0 ? toBarEnd / 2 : (beatsPerBar + 1) / 2 + toBarEnd / 2);
    }

    size_t beatCount() const { return static_cast<size_t>((slotsPerBar + division - 1) / division); }

    float comesAt(Range range, int slot) const { return spread(range, beatRank(slot), beatCount()); }
    float leavesAt(Range range, int slot) const { return spread(range, beatCount() - 1 - beatRank(slot), beatCount()); }

    /// Space the steps so that moving the knob by the same amount always changes about
    /// as many hits. There is no part of the range where nothing happens.
    void evenOut(Sequence& varied, float side) const
    {
        // Drums that change at the same time do so one after the other, and so do the bars
        // of a pair: the second one is the busier of the two
        using Step = std::tuple<float, uint8_t, int>;
        const auto stepOf = [&](const Note& note) -> std::optional<Step> {
            const float distance = side * note.busyness;
            if (distance <= 0.0f || note.busyness <= -1.0f)
                return {};

            const bool isSecond = static_cast<int>((note.timestamp + 0.1) / quartersPerBar) % 2 == 1;
            return Step { distance, note.number, isSecond == (side > 0.0f) ? 0 : 1 };
        };

        std::map<Step, int> counts;
        for (const auto& note : varied) {
            if (const auto step = stepOf(note))
                ++counts[*step];
        }
        if (counts.empty())
            return;

        int total { 0 };
        for (const auto& [step, count] : counts)
            total += count;

        const int beforeLast = total - counts.rbegin()->second;
        std::map<Step, float> evened;
        int before { 0 };
        for (const auto& [step, count] : counts) {
            const float ratio = beforeLast > 0 ? static_cast<float>(before) / static_cast<float>(beforeLast) : 0.5f;
            evened[step] = side * (firstStep + (lastStep - firstStep) * ratio);
            before += count;
        }
        for (auto& note : varied) {
            if (const auto step = stepOf(note))
                note.busyness = evened[*step];
        }
    }

    /// Take the ornaments out first, down to the pulse
    void thin(Sequence& varied) const
    {
        // The pulse stays: offbeat hats as in ska, a train beat on the snare, or a kick
        // on all the beats as in disco
        const auto isCymbal = [](const Note& note) { return roleOf(note.number) == Role::Cymbal; };
        const auto isLoudSnare = [this](const Note& note) { return isSnareLike(roleOf(note.number)) && !isGhost(note); };
        const auto isKick = [](const Note& note) { return roleOf(note.number) == Role::Kick; };
        const double beats = totalSlots() / static_cast<double>(division);
        const bool keepsCymbalOffbeats = countAt(offbeat(), isCymbal) > 1.5 * countAt(0, isCymbal);
        const bool keepsSnareOffbeats = countAt(offbeat(), isLoudSnare) > std::max(0.5 * beats, 1.5 * countAt(0, isLoudSnare));
        const bool keepsKicks = countAt(0, isKick) > 0.75 * beats;

        // Hits at the same place of the bar leave together, the quietest first
        using Key = std::pair<int, uint8_t>;
        enum Group { Ghosts, FineKicks, OffbeatKicks, BeatKicks, OffbeatSnares, Others, GroupCount };
        constexpr std::array<Range, GroupCount> ranges { ghostsLeave, fineKicksLeave, kicksLeave, beatKicksLeave,
            offbeatSnaresLeave, othersLeave };
        std::array<std::map<Key, float>, GroupCount> groups;
        std::vector<std::pair<size_t, size_t>> groupOf; // Of the notes that have one

        for (size_t i = 0; i < loop.size(); ++i) {
            const auto& note = loop[i];
            const int slot = slots[i] % slotsPerBar;
            const int place = inBeat(slot);
            const bool isFine = place != 0 && place != offbeat();
            std::optional<Group> group;
            switch (roleOf(note.number)) {
            case Role::Cymbal:
                if (isFine)
                    varied[i].busyness = leavesAt(place == 1 ? firstFineCymbalsLeave : lastFineCymbalsLeave, slot);
                else if (place != 0 && !keepsCymbalOffbeats)
                    varied[i].busyness = leavesAt(note.number == openHat ? openHatsLeave : cymbalsLeave, slot);
                break;
            case Role::PedalHat:
                varied[i].busyness = leavesAt(pedalHatsLeave, slot);
                break;
            case Role::Kick:
                if (isFine)
                    group = FineKicks;
                else if (place != 0)
                    group = OffbeatKicks;
                else if (slot != 0 && slot * 2 != slotsPerBar && !keepsKicks)
                    group = BeatKicks;
                break;
            case Role::Snare:
            case Role::CrossStick:
                if (isGhost(note))
                    group = Ghosts;
                else if (place != 0 && !(place == offbeat() && keepsSnareOffbeats))
                    group = OffbeatSnares;
                break;
            case Role::Other:
                if (place != 0)
                    group = Others;
                break;
            case Role::Crash:
                break;
            }
            if (!group)
                continue;

            // An accent and a ghost note can share a place, in different bars
            const Key key { slot, note.number };
            auto& loudest = groups[*group][key];
            loudest = std::max(loudest, note.velocity);
            groupOf.push_back({ i, static_cast<size_t>(*group) });
        }

        std::array<std::map<Key, float>, GroupCount> thresholds;
        for (size_t group = 0; group < GroupCount; ++group) {
            std::vector<std::pair<float, Key>> order;
            for (const auto& [key, velocity] : groups[group])
                order.push_back({ velocity, key });

            std::sort(order.begin(), order.end());
            for (size_t i = 0; i < order.size(); ++i)
                thresholds[group][order[i].second] = spread(ranges[group], i, order.size());
        }
        for (const auto& [index, group] : groupOf)
            varied[index].busyness = thresholds[group][{ slots[index] % slotsPerBar, loop[index].number }];

        keepEnough(varied, static_cast<size_t>(std::ceil(beats)));
    }

    /// Some beats have little of a pulse, such as on percussions or with brushes: what
    /// would leave last stays, for about a hit per beat
    static void keepEnough(Sequence& varied, size_t count)
    {
        std::vector<float> thresholds;
        for (const auto& note : varied)
            thresholds.push_back(note.busyness);

        std::sort(thresholds.begin(), thresholds.end());
        const float last = thresholds[std::min(count, thresholds.size()) - 1];
        for (auto& note : varied) {
            if (note.busyness <= last)
                note.busyness = -1.0f;
        }
    }

    void add(Sequence& varied, int slot, uint8_t number, float velocity, float busyness) const
    {
        const double late = scatter(slot, number, 1) * timingSpread * bpm / 60.0;
        const double timestamp = std::max(0.0, gridTime(slot) + feel[static_cast<size_t>(inBeat(slot))] + late);
        // The added hits never make the loop longer
        if (timestamp >= bars * quartersPerBar - 0.01)
            return;

        const float touch = 1.0f + velocitySpread * static_cast<float>(scatter(slot, number, 2));
        Note note { timestamp, addedDuration, number, std::clamp(velocity * touch, 0.05f, 1.0f) };
        note.busyness = busyness;
        varied.push_back(note);
    }

    /// Add the best candidates, one after the other as the busyness goes up
    void addBest(Sequence& varied, std::vector<Candidate> candidates, double perBeat, Range range, uint8_t number, float velocity) const
    {
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& lhs, const Candidate& rhs) {
            return lhs.score != rhs.score ? lhs.score > rhs.score : lhs.slot < rhs.slot;
        });
        const auto most = static_cast<size_t>(std::ceil(perBeat * bars * quartersPerBar / beatLength));
        const size_t count = std::min(candidates.size(), most);
        for (size_t i = 0; i < count; ++i)
            add(varied, candidates[i].slot, number, velocity, spread(range, i, count));
    }

    /// Quiet hits around the backbeat. A cross-stick has softer ones, but not as many.
    void addGhosts(Sequence& varied) const
    {
        const auto snare = std::find_if(loop.begin(), loop.end(),
            [](const Note& note) { return roleOf(note.number) == Role::Snare; });
        const float loudest = loudestSnare();
        if (loudest <= 0.0f || slotSeconds < fastestGhost)
            return;

        std::vector<Candidate> candidates;
        for (int slot = 0; slot < totalSlots(); ++slot) {
            const int place = inBeat(slot);
            if (place == 0 || place == offbeat())
                continue;

            if (hasRole(slot, Role::Snare) || hasRole(slot, Role::CrossStick) || hasRole(slot, Role::Kick))
                continue;

            // The hand needs time to get ready for the backbeat
            if (hasBackbeat(slot + 1))
                continue;

            int sinceBackbeat { 1 };
            while (sinceBackbeat < slotsPerBar && !hasBackbeat(slot - sinceBackbeat))
                ++sinceBackbeat;

            double score { 0.3 };
            if (sinceBackbeat == (isTernary ? 1 : 3))
                score = 1.0;
            else if (sinceBackbeat == (isTernary ? 4 : 5))
                score = 0.8;
            else if (sinceBackbeat == 1)
                score = 0.5;

            // Not the same ones in each bar
            candidates.push_back({ slot, score + 0.25 * scatter(slot, 38, 3) });
        }

        if (snare == loop.end()) {
            addBest(varied, std::move(candidates), ghostsPerBeat / 2.0, { 0.5f, 1.0f }, crossStick, 0.5f * loudest);
            return;
        }

        const float ghosts = meanVelocity([this](const Note& note) { return isGhost(note); }, 0.35f * loudest);
        addBest(varied, std::move(candidates), ghostsPerBeat, ghostsCome, snare->number, std::min(ghosts, 0.4f * loudest));
    }

    /// Kicks that lead to the ones of the beat, or answer them
    void addKicks(Sequence& varied) const
    {
        const auto kick = std::find_if(loop.begin(), loop.end(),
            [](const Note& note) { return roleOf(note.number) == Role::Kick; });
        if (kick == loop.end())
            return;

        std::vector<Candidate> candidates;
        for (int slot = 0; slot < totalSlots(); ++slot) {
            const int place = inBeat(slot);
            const bool isFine = place != offbeat();
            if (place == 0 || (isFine && (isTernary || place != 3)) || hasRole(slot, Role::Kick) || hasBackbeat(slot))
                continue;

            const bool isClose = hasRole(slot - 1, Role::Kick) || hasRole(slot + 1, Role::Kick);
            if (isClose && slotSeconds < fastestFoot)
                continue;

            const int nextBeat = slot + division - place;
            double score { 0.0 };
            if (hasRole(nextBeat, Role::Kick) && !hasBackbeat(nextBeat))
                score = isFine ? 0.8 : 1.0;
            else if (hasRole(slot - place, Role::Kick))
                score = isFine ? 0.3 : 0.5;
            else
                continue;

            candidates.push_back({ slot, score + 0.1 * scatter(slot, 36, 3) });
        }
        const float velocity = meanVelocity([](const Note& note) { return roleOf(note.number) == Role::Kick; }, 0.7f);
        addBest(varied, std::move(candidates), kicksPerBeat, kicksCome, kick->number, 0.85f * velocity);
    }

    /// The hat or the ride goes to the next subdivision, if a hand can play it
    void addCymbals(Sequence& varied) const
    {
        std::map<uint8_t, int> counts;
        std::array<int, 4> places {};
        for (size_t i = 0; i < loop.size(); ++i) {
            if (roleOf(loop[i].number) != Role::Cymbal)
                continue;

            ++places[static_cast<size_t>(inBeat(slots[i]))];
            if (loop[i].number != openHat)
                ++counts[loop[i].number];
        }
        if (counts.empty())
            return;

        const auto steady = std::max_element(counts.begin(), counts.end(),
            [](const auto& lhs, const auto& rhs) { return lhs.second < rhs.second; })->first;
        const float velocity = 0.75f * meanVelocity([steady](const Note& note) { return note.number == steady; }, 0.5f);
        const auto fill = [&](int place, Range range, size_t mostBeats) {
            for (int slot = place; slot < totalSlots(); ++slot) {
                if (inBeat(slot) != place || beatRank(slot) >= mostBeats || hasRole(slot, Role::Cymbal))
                    continue;

                // An open hat rings
                if (has(slot - 1, [](const Note& note) { return note.number == openHat; }))
                    continue;

                add(varied, slot, steady, velocity, comesAt(range, slot));
            }
        };

        const double beats = bars * quartersPerBar / beatLength;
        const double fastest = isRide(steady) ? fastestRide : fastestHand;
        if (places[2] < 0.6 * beats) {
            fill(offbeat(), cymbalsCome, beatCount());
        } else if (slotSeconds >= fastest && isTernary) {
            // The ride keeps its swing
            if (!isRide(steady))
                fill(1, lastFineCymbalsCome, beatCount());
        } else if (slotSeconds >= fastest) {
            fill(3, firstFineCymbalsCome, beatCount());
            fill(1, lastFineCymbalsCome, beatCount());
        } else if (slotSeconds >= fastestGhost && !isTernary) {
            // Too fast to go on, but not for a skip note here and there
            fill(3, lastFineCymbalsCome, (beatCount() + 1) / 2);
        }

        if (isCompound && slotSeconds / 2.0 >= fastest)
            addSixteenths(varied, steady, velocity);
    }

    /// Between the eighth notes of a compound signature, such as 6/8
    void addSixteenths(Sequence& varied, uint8_t steady, float velocity) const
    {
        for (int slot = 0; slot < totalSlots(); ++slot) {
            const double timestamp = gridTime(slot) + beatLength / division / 2.0;
            const bool isTaken = std::any_of(loop.begin(), loop.end(), [&](const Note& note) {
                return roleOf(note.number) == Role::Cymbal && std::abs(note.timestamp - timestamp) < 0.1;
            });
            if (isTaken || timestamp >= bars * quartersPerBar - 0.01)
                continue;

            // The ones that lead to a beat first
            const Range range = inBeat(slot) == division - 1 ? firstFineCymbalsCome : lastFineCymbalsCome;
            const float touch = 1.0f + velocitySpread * static_cast<float>(scatter(slot, steady, 4));
            const double late = scatter(slot, steady, 5) * timingSpread * bpm / 60.0;
            Note note { timestamp + late, addedDuration, steady, std::clamp(velocity * touch, 0.05f, 1.0f) };
            note.busyness = comesAt(range, slot) + 0.01f * static_cast<float>(inBeat(slot));
            varied.push_back(note);
        }
    }

    /// The foot keeps the time under a ride
    void addPedalHats(Sequence& varied) const
    {
        int rides { 0 };
        int hats { 0 };
        for (const auto& note : loop) {
            rides += isRide(note.number) ? 1 : 0;
            hats += note.number == 42 || note.number == openHat ? 1 : 0;
        }
        if (rides == 0 || hats > 0)
            return;

        const float velocity = meanVelocity([](const Note& note) { return roleOf(note.number) == Role::PedalHat; }, 0.45f);
        for (int slot = 0; slot < totalSlots(); ++slot) {
            if (inBeat(slot) == 0 && !hasRole(slot, Role::PedalHat))
                add(varied, slot, 44, 0.8f * velocity, comesAt(pedalHatsCome, slot));
        }
    }

    const Sequence& loop;
    double quartersPerBar;
    double bpm;
    int bars;
    double beatLength { 1.0 };
    bool isCompound { false };
    bool isTernary { false };
    int division { 4 };
    int slotsPerBar { 16 };
    double slotSeconds { 0.125 };
    std::vector<int> slots; // Of each note of the loop
    std::map<int, std::vector<const Note*>> hits;
    std::array<double, 4> feel {};
};

}

void prepareVariations(BeatDescription& beat)
{
    for (auto& part : beat.parts) {
        if (part.mainLoop.empty())
            continue;

        Groove groove { part.mainLoop, beat };
        part.variedLoop = groove.vary();
        groove.describe(part.variedLoop, loopEvenness, loopFlatness);
        for (auto& fill : part.fills)
            groove.describe(fill, fillEvenness, fillFlatness);

        if (part.transition)
            groove.describe(*part.transition, fillEvenness, fillFlatness);
    }

    const auto& firstLoop = beat.parts.front().mainLoop;
    if (firstLoop.empty())
        return;

    const Groove groove { firstLoop, beat };
    for (auto* sequence : { &beat.intro, &beat.ending, &beat.breakFill }) {
        if (*sequence)
            groove.describe(**sequence, fillEvenness, fillFlatness);
    }
}

}
