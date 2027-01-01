#include "Performer.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <filesystem>
#include <string>

using namespace batteur;
using batteur_render::Performance;
using batteur_render::PerformanceOptions;
using batteur_render::perform;

namespace {

// At 120 bpm and 48 kHz a 4/4 bar lasts exactly two seconds
constexpr int64_t samplesPerBar { 96000 };

Sequence makeSequence(uint8_t number, std::initializer_list<double> timestamps)
{
    Sequence sequence;
    for (double timestamp : timestamps)
        sequence.emplace_back(timestamp, 0.125, number, 0.8f);
    return sequence;
}

Part makePart(const char* name, uint8_t number)
{
    Part part;
    part.name = name;
    part.mainLoop = makeSequence(number, { 0.0, 1.0, 2.0, 3.0 });
    part.accent = Accent { static_cast<uint8_t>(number + 70), 0.9f };
    return part;
}

/// Fills and transitions with an explicit length take over right on the bar line
Sequence makeBar(uint8_t number, std::initializer_list<double> timestamps)
{
    auto sequence = makeSequence(number, timestamps);
    sequence.bars = 1;
    return sequence;
}

/// Parts on notes 36 and 37, fills on 40, transitions on 41 and the ending on 42
BeatDescription makeBeat()
{
    BeatDescription beat;
    beat.name = "Test";
    beat.bpm = 120.0f;
    beat.quartersPerBar = 4.0;
    beat.signature = { 4, 4 };
    for (uint8_t number : { 36, 37 }) {
        auto part = makePart(number == 36 ? "First" : "Second", number);
        part.fills.push_back(makeBar(40, { 0.0, 1.0, 2.0, 2.5, 3.0 }));
        part.transition = makeBar(41, { 0.0, 1.0, 2.0, 3.0 });
        beat.parts.push_back(part);
    }
    beat.ending = makeSequence(42, { 0.0, 1.0, 2.0 });
    return beat;
}

/// Bars in which a note is hit, without repetition
std::vector<int64_t> barsWith(const Performance& performance, uint8_t number)
{
    std::vector<int64_t> bars;
    for (const auto& note : performance.notes) {
        // Times are truncated to a sample by the player
        const auto bar = (note.time + 2) / samplesPerBar;
        if (note.number == number && note.velocity > 0.0f && (bars.empty() || bars.back() != bar))
            bars.push_back(bar);
    }
    return bars;
}

size_t countCues(const Performance& performance, const std::string& name)
{
    return std::count_if(performance.cues.begin(), performance.cues.end(),
        [&](const batteur_render::Cue& cue) { return cue.name == name; });
}

void checkNotesAreReleased(const Performance& performance)
{
    int held[128] {};
    for (const auto& note : performance.notes)
        held[note.number] = note.velocity > 0.0f ? 1 : 0;

    for (int count : held)
        REQUIRE(count == 0);
}

}

TEST_CASE("[Performer] Plays the parts, fills, transitions and ending on the bar")
{
    const auto beat = makeBeat();
    PerformanceOptions options;
    options.minimumSeconds = 0.0;
    const auto performance = perform(beat, options);

    using Bars = std::vector<int64_t>;
    REQUIRE(barsWith(performance, 36) == Bars { 0, 1, 2, 4, 5, 6 });
    REQUIRE(barsWith(performance, 41) == Bars { 7 });
    REQUIRE(barsWith(performance, 37).front() == 8);
    REQUIRE(barsWith(performance, 40) == Bars { 3, 11 });
    REQUIRE(barsWith(performance, 42) == Bars { 16 });
    // The accent of the second part, when it starts
    REQUIRE(barsWith(performance, 107).front() == 8);
    checkNotesAreReleased(performance);
}

TEST_CASE("[Performer] Goes through the parts again until the requested duration")
{
    const auto beat = makeBeat();
    PerformanceOptions options;
    options.minimumSeconds = 60.0;
    const auto performance = perform(beat, options);
    REQUIRE(countCues(performance, "First") == 2);
    REQUIRE(countCues(performance, "Second") == 2);
    REQUIRE(performance.cues.back().name == "Ending");
    REQUIRE(performance.cues.back().time >= 60 * 48000);
}

TEST_CASE("[Performer] The seed determines the performance")
{
    const auto beat = makeBeat();
    PerformanceOptions options;
    options.minimumSeconds = 120.0;
    const auto timesOf = [&](unsigned seed) {
        options.seed = seed;
        std::vector<int64_t> times;
        for (const auto& note : perform(beat, options).notes)
            times.push_back(note.time);
        return times;
    };
    REQUIRE(timesOf(1) == timesOf(1));
    bool anyDifference = false;
    for (unsigned seed = 2; seed < 6; ++seed)
        anyDifference = anyDifference || timesOf(seed) != timesOf(1);
    REQUIRE(anyDifference);
}

TEST_CASE("[Performer] An accent is left out when the fill ends with a crash")
{
    auto beat = makeBeat();
    beat.parts[0].transition = makeSequence(49, { 0.0, 4.0 });
    PerformanceOptions options;
    options.minimumSeconds = 0.0;
    const auto performance = perform(beat, options);
    const auto accentBars = barsWith(performance, 107);
    REQUIRE(std::find(accentBars.begin(), accentBars.end(), 8) == accentBars.end());
}

TEST_CASE("[Performer] A lone groove without an ending stops on a last hit")
{
    BeatDescription beat = makeBeat();
    beat.ending.reset();
    beat.parts.clear();
    beat.parts.push_back(makePart("Only", 36));
    PerformanceOptions options;
    options.minimumSeconds = 10.0;
    const auto performance = perform(beat, options);
    REQUIRE(barsWith(performance, 36) == std::vector<int64_t> { 0, 1, 2, 3, 4, 5, 6, 7, 8 });
    REQUIRE(barsWith(performance, 106) == std::vector<int64_t> { 8 });
    checkNotesAreReleased(performance);
}

TEST_CASE("[Performer] Moves on without fills or transitions, and plays the break")
{
    auto beat = makeBeat();
    for (auto& part : beat.parts) {
        part.fills.clear();
        part.transition.reset();
    }
    beat.breakFill = makeBar(43, { 0.0, 1.0 });
    PerformanceOptions options;
    options.minimumSeconds = 0.0;
    const auto performance = perform(beat, options);
    REQUIRE(barsWith(performance, 36) == std::vector<int64_t> { 0, 1, 2, 3 });
    REQUIRE(barsWith(performance, 37).front() == 4);
    REQUIRE(barsWith(performance, 43) == std::vector<int64_t> { 7 });
}

TEST_CASE("[Performer] All the bundled beats play through")
{
    int count = 0;
    for (const auto& entry : std::filesystem::directory_iterator("beats")) {
        if (entry.path().extension() != ".json")
            continue;

        INFO(entry.path().string());
        std::error_code error;
        const auto beat = BeatDescription::buildFromFile(entry.path(), error);
        REQUIRE(beat);
        PerformanceOptions options;
        options.minimumSeconds = 0.0;
        const auto performance = perform(*beat, options);
        for (const auto& part : beat->parts)
            REQUIRE(countCues(performance, part.name) >= 1);

        checkNotesAreReleased(performance);
        ++count;
    }
    REQUIRE(count > 0);
}

TEST_CASE("[Performer] The accents and the last hit follow the intensity")
{
    auto beat = makeBeat();
    beat.ending.reset();
    beat.parts.resize(1);
    beat.parts[0].fills.clear();
    beat.parts[0].transition.reset();
    const auto lastVelocities = [&](float intensity) {
        PerformanceOptions options;
        options.intensity = intensity;
        float kick { 0.0f };
        float accent { 0.0f };
        for (const auto& note : perform(beat, options).notes) {
            if (note.velocity > 0.0f)
                (note.number == 36 ? kick : accent) = note.velocity;
        }
        return std::pair { kick, accent };
    };
    CHECK( lastVelocities(0.0f) == std::pair { 1.0f, 0.9f } );
    CHECK( lastVelocities(-1.0f).first < 0.7f );
    CHECK( lastVelocities(-1.0f).second < 0.6f );
    CHECK( lastVelocities(1.0f).second > 0.9f );
}
