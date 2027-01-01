#include "Performer.h"

#include "Player.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <set>

namespace batteur_render {

using batteur::BeatDescription;
using batteur::Part;
using batteur::Player;
using batteur::Sequence;

namespace {

constexpr int blockSize { 32 };
constexpr double never { std::numeric_limits<double>::infinity() };

// Commands are given this long before the bar line they aim for, in quarters.
// The player makes a fill wait for the next bar in the last 0.7 quarter of one.
constexpr double anticipation { 0.6 };
// Same for a fill joined halfway, which starts right away
constexpr double halfwayAnticipation { 0.05 };
// A fill starting that close to the end of its first bar is a pickup
constexpr double pickupLength { 0.7 };
constexpr double maxClosingHitLateness { 0.05 };

// The last phrase of a section leads to the next one
constexpr int maxFillsPerSection { 2 };

constexpr uint8_t kickNote { 36 };
constexpr uint8_t crashNote { 49 };
constexpr double accentLength { 0.25 };
constexpr double crashProximity { 0.15 };

constexpr double fillAccentProbability { 0.7 };
constexpr double phraseAccentProbability { 0.4 };
constexpr double halfwayFillProbability { 0.35 };

/// Number of bars of the groove that a fill or transition replaces
int replacedBars(const Sequence& sequence, double quartersPerBar)
{
    if (sequence.empty())
        return 1;

    if (sequence.bars > 0)
        return static_cast<int>(batteur::barCount(sequence, quartersPerBar));

    const double last = sequence.back().timestamp;
    int bars = static_cast<int>(last / quartersPerBar);
    const bool closingHit = bars > 0 && last - bars * quartersPerBar <= maxClosingHitLateness;
    if (!closingHit)
        ++bars;

    if (sequence.front().timestamp > quartersPerBar - pickupLength)
        --bars;

    return bars;
}

int loopBars(const Part& part, double quartersPerBar)
{
    return std::max(1, static_cast<int>(std::ceil(batteur::barCount(part.mainLoop, quartersPerBar))));
}

/// Phrases last a whole number of loops, over 4 to 8 bars
int phraseBars(int loop)
{
    int bars = loop;
    while (bars < 4)
        bars += loop;

    return std::min(bars, 8);
}

class Performer {
public:
    Performer(const BeatDescription& beat, const PerformanceOptions& options)
        : beat(beat)
        , varied(beat)
        , options(options)
        , random(options.seed)
        , quartersPerBar(beat.quartersPerBar)
        , samplesPerQuarter(options.sampleRate * 60.0 / (options.tempo > 0.0 ? options.tempo : beat.bpm))
    {
    }

    Performance play()
    {
        if (!player.loadBeat(varied))
            return {};

        player.setSampleRate(options.sampleRate);
        player.setBusyness(options.busyness);
        player.setIntensity(options.intensity);
        player.setTightness(options.tightness);
        if (options.tempo > 0.0)
            player.setTempo(options.tempo);

        player.setNoteCallback([this](int delay, uint8_t number, float velocity) {
            result.notes.push_back({ now + delay, number, velocity });
        });

        if (beat.intro)
            addCue(0.0, "Intro");

        player.start();
        auto previousState = player.getState();
        while (true) {
            if (static_cast<double>(now) >= commandTime * samplesPerQuarter) {
                commandTime = never;
                if (command == Command::Cut) {
                    cut();
                    break;
                }

                sendCommand();
            }

            player.tick(blockSize);
            const auto state = player.getState();
            if (state == Player::State::Playing && previousState != state)
                land(static_cast<int>(std::lround(static_cast<double>(now) / samplesPerQuarter / quartersPerBar)));

            now += blockSize;
            previousState = state;
            if (state == Player::State::Stopped)
                break;
        }

        // The note offs left after the ending
        for (double tail = 0.0; tail < quartersPerBar * samplesPerQuarter; tail += blockSize) {
            player.tick(blockSize);
            now += blockSize;
        }

        addAccents();
        startAtFirstNote();
        return std::move(result);
    }

private:
    enum class Command { Fill, Break, Next, FillThenNext, Stop, Cut };

    struct AccentHit {
        double time; // in quarters
        int partIndex;
    };

    bool chance(double probability)
    {
        // The standard distributions differ between implementations
        return static_cast<double>(random()) < probability * 4294967296.0;
    }

    void addCue(double quarters, std::string name)
    {
        result.cues.push_back({ static_cast<int64_t>(quarters * samplesPerQuarter), std::move(name) });
    }

    void sendCommand()
    {
        switch (command) {
        case Command::Fill:
            player.fillIn();
            break;
        case Command::Break:
            player.playBreak();
            break;
        case Command::FillThenNext:
            player.fillIn();
            player.next();
            break;
        case Command::Next:
            player.next();
            break;
        case Command::Stop:
            player.stop();
            break;
        case Command::Cut:
            break;
        }
    }

    /// The groove starts on this bar, from the start of the song, or after an
    /// intro, a fill or a transition: decide what comes next, and when
    void land(int bar)
    {
        const int partIndex = player.getPartIndex();
        const auto& part = beat.parts[partIndex];
        const double landingTime = bar * quartersPerBar;
        const int loop = loopBars(part, quartersPerBar);
        const int phrase = phraseBars(loop);
        const bool sectionStarts = !inSection;

        if (sectionStarts) {
            inSection = true;
            fillsInSection = 0;
            addCue(landingTime, part.name);
        }

        if (bar > 0 && (sectionStarts || chance(fillAccentProbability)))
            accents.push_back({ landingTime, partIndex });

        // Second time around, the groove is known: spice it up
        const bool allPartsPlayed = sectionsPlayed >= static_cast<int>(beat.parts.size());
        if (allPartsPlayed && phrase >= 4 && chance(phraseAccentProbability))
            accents.push_back({ landingTime + phrase / 2 * quartersPerBar, partIndex });

        // A long loop is only heard in full once
        const int phraseEnd = bar + (!sectionStarts && loop > 4 ? 4 : phrase);

        if (sectionStarts && beat.breakFill && !breakPlayed && sectionsPlayed > 0) {
            breakPlayed = true;
            ++fillsInSection;
            schedule(Command::Break, *beat.breakFill, bar, phraseEnd, "Break");
            return;
        }

        if (fillsInSection < std::min(maxFillsPerSection, static_cast<int>(part.fills.size()))) {
            ++fillsInSection;
            scheduleFill(part, bar, phraseEnd);
            return;
        }

        inSection = false;
        ++sectionsPlayed;

        const double seconds = phraseEnd * quartersPerBar * samplesPerQuarter / options.sampleRate;
        if (sectionsPlayed >= static_cast<int>(beat.parts.size()) && seconds >= options.minimumSeconds) {
            scheduleEnding(phraseEnd);
            return;
        }

        const int nextIndex = (partIndex + 1) % static_cast<int>(beat.parts.size());
        if (part.transition) {
            schedule(Command::Next, *part.transition, bar, phraseEnd, "Transition");
        } else if (!part.fills.empty()) {
            // A fill makes for a better transition than none
            schedule(Command::FillThenNext, part.fills[player.getFillIndex()], bar, phraseEnd,
                "Fill " + std::to_string(player.getFillIndex() + 1));
        } else if (nextIndex != partIndex) {
            // The next part comes at the end of the loop
            command = Command::Next;
            commandTime = (bar + std::max(1, phrase / loop) * loop) * quartersPerBar - anticipation;
        } else {
            // A lone groove: nothing to do but let it play
            const double barSeconds = quartersPerBar * samplesPerQuarter / options.sampleRate;
            const int bars = std::max(phrase, static_cast<int>(std::ceil(options.minimumSeconds / barSeconds)) - bar);
            scheduleEnding(bar + (bars + phrase - 1) / phrase * phrase);
        }
    }

    void schedule(Command newCommand, const Sequence& sequence, int bar, int endBar, std::string cue)
    {
        const int startBar = std::max(bar + 1, endBar - replacedBars(sequence, quartersPerBar));
        command = newCommand;
        commandTime = startBar * quartersPerBar - anticipation;
        addCue(startBar * quartersPerBar, std::move(cue));
    }

    void scheduleFill(const Part& part, int bar, int endBar)
    {
        const int index = player.getFillIndex();
        const auto& fill = part.fills[index];
        std::string cue = "Fill " + std::to_string(index + 1);

        const double halfway = beat.signature.num / 2 * 4.0 / beat.signature.denom;
        const auto notesAfterHalf = std::count_if(fill.begin(), fill.end(), [&](const batteur::Note& note) {
            return note.timestamp >= halfway - halfwayAnticipation && note.timestamp < quartersPerBar - pickupLength;
        });
        const bool canJoinHalfway = replacedBars(fill, quartersPerBar) == 1
            && fill.front().timestamp < halfway - halfwayAnticipation
            && notesAfterHalf > 1;
        if (sectionsPlayed > 0 && canJoinHalfway && chance(halfwayFillProbability)) {
            const double joinTime = (endBar - 1) * quartersPerBar + halfway;
            command = Command::Fill;
            commandTime = joinTime - halfwayAnticipation;
            addCue(joinTime, cue + " (second half)");
            return;
        }

        schedule(Command::Fill, fill, bar, endBar, std::move(cue));
    }

    void scheduleEnding(int bar)
    {
        if (beat.ending) {
            command = Command::Stop;
            commandTime = bar * quartersPerBar - anticipation;
            addCue(bar * quartersPerBar, "Ending");
        } else {
            command = Command::Cut;
            commandTime = bar * quartersPerBar;
            addCue(commandTime, "Last hit");
        }
    }

    /// Without an ending, the player would go on up to the end of the loop: stop
    /// on the bar line with a last hit instead
    void cut()
    {
        const auto end = static_cast<int64_t>(std::llround(commandBarTime() * samplesPerQuarter));
        const int partIndex = player.getPartIndex();
        const auto& groove = beat.parts[partIndex].mainLoop;
        player.allOff();

        auto& notes = result.notes;
        const auto isPastEnd = [end](const PerformedNote& note) { return note.time >= end; };
        notes.erase(std::remove_if(notes.begin(), notes.end(), isPastEnd), notes.end());

        std::set<uint8_t> held;
        for (const auto& note : notes) {
            if (note.velocity > 0.0f)
                held.insert(note.number);
            else
                held.erase(note.number);
        }
        for (const auto number : held)
            notes.push_back({ end, number, 0.0f });

        const bool hasKick = std::any_of(groove.begin(), groove.end(),
            [](const batteur::Note& note) { return note.number == kickNote; });
        if (hasKick)
            addHit(end, kickNote, player.accentVelocity(1.0f));

        accents.push_back({ commandBarTime(), partIndex });
    }

    /// The bar line closest to the current time, in quarters
    double commandBarTime() const
    {
        return std::round(static_cast<double>(now) / samplesPerQuarter / quartersPerBar) * quartersPerBar;
    }

    void addHit(int64_t time, uint8_t number, float velocity)
    {
        result.notes.push_back({ time, number, velocity });
        result.notes.push_back({ time + static_cast<int64_t>(accentLength * samplesPerQuarter), number, 0.0f });
    }

    /// Fills often end with a crash of their own, which only shows once they
    /// are played, hence the accents added last
    void addAccents()
    {
        const auto proximity = crashProximity * samplesPerQuarter;
        for (const auto& hit : accents) {
            const auto accent = beat.parts[hit.partIndex].accent.value_or(batteur::Accent { crashNote });
            const auto time = static_cast<int64_t>(std::llround(hit.time * samplesPerQuarter));
            const bool crashed = std::any_of(result.notes.begin(), result.notes.end(), [&](const PerformedNote& note) {
                const bool isCrash = note.number == accent.number || note.number == crashNote
                    || note.number == 52 || note.number == 55 || note.number == 57;
                return isCrash && note.velocity > 0.0f
                    && std::abs(static_cast<double>(note.time - time)) <= proximity;
            });
            if (!crashed)
                addHit(time, accent.number, player.accentVelocity(accent.velocity));
        }

        std::stable_sort(result.notes.begin(), result.notes.end(), [](const PerformedNote& lhs, const PerformedNote& rhs) {
            // Note offs first, so that they never cut a hit starting at their time
            if (lhs.time != rhs.time)
                return lhs.time < rhs.time;

            return lhs.velocity <= 0.0f && rhs.velocity > 0.0f;
        });
    }

    /// Intros may only hold a pickup at the end of a silent bar
    void startAtFirstNote()
    {
        if (result.notes.empty())
            return;

        const auto start = result.notes.front().time;
        for (auto& note : result.notes)
            note.time -= start;

        for (auto& cue : result.cues)
            cue.time = std::max<int64_t>(0, cue.time - start);
    }

    const BeatDescription& beat;
    const batteur::VariedBeat varied;
    const PerformanceOptions& options;
    std::mt19937 random;
    const double quartersPerBar;
    const double samplesPerQuarter;

    Player player;
    Performance result;
    std::vector<AccentHit> accents;
    int64_t now { 0 };
    Command command { Command::Fill };
    double commandTime { never }; // in quarters
    bool inSection { false };
    int fillsInSection { 0 };
    int sectionsPlayed { 0 };
    bool breakPlayed { false };
};

}

Performance perform(const BeatDescription& beat, const PerformanceOptions& options)
{
    return Performer { beat, options }.play();
}

}
