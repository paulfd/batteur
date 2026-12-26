#include "Player.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <algorithm>
#include <cmath>
#include <string>

using namespace Catch::literals;
using Catch::Approx;
using namespace batteur;

namespace {

constexpr double sampleRate { 48000.0 };
constexpr double testBpm { 120.0 };
// At 120 bpm and 48 kHz a quarter note lasts exactly half a second
constexpr int samplesPerQuarter { 24000 };
constexpr int samplesPerBar { 4 * samplesPerQuarter };

/// Stops half a beat short of `samples`. When a recording window starts right
/// on the downbeat, the note sitting exactly on its far edge may be dispatched
/// either side of it depending on how the position rounds; shortening the
/// window keeps the count unambiguous.
constexpr int almost(int samples) { return samples - samplesPerQuarter / 2; }

// Note numbers, one per sequence, so that the origin of every event is
// unambiguous in the recorded timeline.
constexpr uint8_t introNote { 40 };
constexpr uint8_t firstPartNote { 36 };
constexpr uint8_t secondPartNote { 37 };
constexpr uint8_t firstFillNote { 38 };
constexpr uint8_t secondFillNote { 39 };
constexpr uint8_t transitionNote { 45 };
constexpr uint8_t endingNote { 49 };

Sequence makeSequence(uint8_t number, std::initializer_list<double> timestamps, float velocity = 0.8f)
{
    Sequence sequence;
    for (double timestamp : timestamps)
        sequence.emplace_back(timestamp, 0.25, number, velocity);
    return sequence;
}

/// A single bar of quarter notes, looping forever
Sequence makeLoop(uint8_t number)
{
    return makeSequence(number, { 0.0, 1.0, 2.0, 3.0 });
}

/// Eight sixteenth notes filling the second half of a bar
Sequence makeFill(uint8_t number)
{
    return makeSequence(number, { 2.0, 2.25, 2.5, 2.75, 3.0, 3.25, 3.5, 3.75 });
}

/// Appends a part looping on a single note, so that the part being heard is
/// unambiguous
void addPart(BeatDescription& beat, const char* name, uint8_t number)
{
    Part part;
    part.name = name;
    part.mainLoop = makeLoop(number);
    beat.parts.push_back(std::move(part));
}

BeatDescription makeBeat()
{
    BeatDescription beat;
    beat.name = "Test beat";
    beat.group = "Tests";
    beat.bpm = static_cast<float>(testBpm);
    beat.quartersPerBar = 4.0;
    beat.signature = { 4, 4 };
    addPart(beat, "First", firstPartNote);
    return beat;
}

/// A two part beat, the second one looping on `secondPartNote`
BeatDescription makeTwoPartBeat()
{
    auto beat = makeBeat();
    addPart(beat, "Second", secondPartNote);
    return beat;
}

/// Records every note event the player emits on an absolute sample timeline.
class Recorder {
public:
    struct Event {
        long long time;
        uint8_t number;
        float velocity;
    };

    explicit Recorder(Player& player)
    {
        player.setNoteCallback([this](int delay, uint8_t number, float velocity) {
            events.push_back({ elapsed + delay, number, velocity });
        });
    }

    void tick(Player& player, int sampleCount)
    {
        player.tick(sampleCount);
        elapsed += sampleCount;
    }

    /// Ticks for a total of `sampleCount` samples, in blocks of `blockSize`
    void run(Player& player, int sampleCount, int blockSize = 256)
    {
        for (int done = 0; done < sampleCount; done += blockSize)
            tick(player, std::min(blockSize, sampleCount - done));
    }

    std::vector<Event> notesOn() const
    {
        std::vector<Event> returned;
        for (const Event& event : events)
            if (event.velocity > 0.0f)
                returned.push_back(event);
        return returned;
    }

    std::vector<long long> onsetsOf(uint8_t number) const
    {
        std::vector<long long> returned;
        for (const Event& event : notesOn())
            if (event.number == number)
                returned.push_back(event.time);
        return returned;
    }

    size_t countOf(uint8_t number) const { return onsetsOf(number).size(); }

    bool heard(uint8_t number) const { return countOf(number) > 0; }

    void clear() { events.clear(); }

    std::vector<Event> events;
    long long elapsed { 0 };
};

/// A player wired up to a recorder, a fixed sample rate and a loaded beat.
struct Fixture {
    explicit Fixture(const BeatDescription& beat)
        : recorder(player)
    {
        player.setSampleRate(sampleRate);
        REQUIRE( player.loadBeatDescription(beat) );
    }

    /// Starts the player and returns once the transport is actually running
    void startAndSettle()
    {
        player.start();
        recorder.tick(player, 64);
    }

    Player player;
    Recorder recorder;
};

/// Ticks in small blocks until `predicate` holds, rather than guessing how
/// many samples a given transition takes.
template <class F>
void runUntil(Fixture& fixture, F predicate)
{
    for (int i = 0; i < 20000; ++i) {
        if (predicate())
            return;
        fixture.recorder.tick(fixture.player, 64);
    }
    FAIL("The player never reached the expected state");
}

}

TEST_CASE("[Player] Fresh player")
{
    Player player;
    REQUIRE( player.getState() == Player::State::Stopped );
    REQUIRE( !player.isPlaying() );
    REQUIRE( player.getBeatDescription() == nullptr );
    REQUIRE( player.getCurrentSequence() == nullptr );
    REQUIRE( player.getCurrentPartName() == nullptr );
    REQUIRE( player.getTempo() == 120.0_a );
    REQUIRE( player.getBarPosition() == 0.0_a );
    REQUIRE( player.getSequencePosition() == 0.0_a );
    REQUIRE( player.getPartIndex() == 0 );
    REQUIRE( player.getFillIndex() == 0 );
}

TEST_CASE("[Player] Ticking without a beat does nothing")
{
    Player player;
    Recorder recorder { player };
    player.start();
    recorder.run(player, samplesPerBar);
    REQUIRE( recorder.events.empty() );
    REQUIRE( player.getState() == Player::State::Stopped );
}

TEST_CASE("[Player] A beat without parts is rejected")
{
    BeatDescription beat;
    beat.name = "Empty";
    beat.bpm = 100.0f;
    beat.quartersPerBar = 4.0;

    Player player;
    REQUIRE( !player.loadBeatDescription(beat) );
    REQUIRE( player.getBeatDescription() == nullptr );
}

TEST_CASE("[Player] Loading a beat picks up its tempo")
{
    auto beat = makeBeat();
    beat.bpm = 90.0f;

    Player player;
    REQUIRE( player.loadBeatDescription(beat) );
    REQUIRE( player.getBeatDescription() == &beat );
    REQUIRE( player.getTempo() == 90.0_a );
    REQUIRE( player.getState() == Player::State::Stopped );
    REQUIRE( std::string(player.getCurrentPartName()) == "First" );
}

TEST_CASE("[Player] Transport commands only take effect on the next tick")
{
    auto beat = makeBeat();
    Fixture fixture { beat };

    REQUIRE( fixture.player.start() );
    REQUIRE( fixture.player.getState() == Player::State::Stopped );
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.player.isPlaying() );
    REQUIRE( fixture.player.getCurrentSequence() == &beat.parts[0].mainLoop );
}

TEST_CASE("[Player] Starting twice is a no-op")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    fixture.player.start();

    fixture.recorder.run(fixture.player, samplesPerBar / 2);
    fixture.player.start();
    fixture.recorder.run(fixture.player, almost(samplesPerBar / 2));

    REQUIRE( fixture.player.getState() == Player::State::Playing );
    // The extra start did not requeue the main loop
    REQUIRE( fixture.recorder.countOf(firstPartNote) == 4 );
}

TEST_CASE("[Player] A single bar is played back in time")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    // The start message is handled at the top of the tick, so the downbeat
    // lands at the very beginning of the first block
    fixture.player.start();
    fixture.recorder.tick(fixture.player, samplesPerBar);

    const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
    REQUIRE( onsets.size() == 4 );
    REQUIRE( onsets[0] == 0 );
    REQUIRE( onsets[1] == samplesPerQuarter );
    REQUIRE( onsets[2] == 2 * samplesPerQuarter );
    REQUIRE( onsets[3] == 3 * samplesPerQuarter );

    // Each 0.25-quarter note has a corresponding note-off at the right time.
    REQUIRE( fixture.recorder.events.size() == 8 );
    std::vector<long long> offTimes;
    for (const auto& event : fixture.recorder.events) {
        REQUIRE( event.number == firstPartNote );
        if (event.velocity == 0.0f)
            offTimes.push_back(event.time);
    }
    REQUIRE( offTimes.size() == onsets.size() );
    for (size_t i = 0; i < onsets.size(); ++i)
        REQUIRE( std::abs(offTimes[i] - onsets[i] - samplesPerQuarter / 4) <= 1 );
}

TEST_CASE("[Player] The main loop keeps looping")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.recorder.clear();

    fixture.recorder.run(fixture.player, 8 * samplesPerBar);
    REQUIRE( fixture.recorder.countOf(firstPartNote) == 32 );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] A loop holding only a downbeat lasts a bar")
{
    // Its last note sits on its first downbeat, so it spans zero bars
    auto beat = makeBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0 });
    Fixture fixture { beat };
    fixture.player.start();

    fixture.recorder.run(fixture.player, almost(4 * samplesPerBar));
    const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
    REQUIRE( onsets.size() == 4 );
    REQUIRE( onsets[3] == Approx(3 * samplesPerBar).margin(1) );
}

TEST_CASE("[Player] Sequences with an explicit length end with silent bars")
{
    auto beat = makeBeat();

    SECTION("A loop")
    {
        beat.parts[0].mainLoop.bars = 2u;
        Fixture fixture { beat };
        fixture.player.start();

        fixture.recorder.run(fixture.player, almost(4 * samplesPerBar));
        const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
        REQUIRE( onsets.size() == 8 );
        REQUIRE( onsets[4] == Approx(2 * samplesPerBar).margin(1) );
    }

    SECTION("An intro is played in full before the main loop starts on its first beat")
    {
        beat.intro = makeSequence(introNote, { 0.0, 1.0, 2.0 });
        beat.intro->bars = 2u;
        Fixture fixture { beat };
        fixture.player.start();

        fixture.recorder.run(fixture.player, almost(3 * samplesPerBar));
        REQUIRE( fixture.recorder.countOf(introNote) == 3 );
        const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
        REQUIRE( onsets.size() == 4 );
        REQUIRE( onsets[0] == Approx(2 * samplesPerBar).margin(1) );
    }

    SECTION("A fill is played in full before returning to the main loop")
    {
        auto fill = makeSequence(firstFillNote, { 0.0, 1.0, 2.0 });
        fill.bars = 2u;
        beat.parts[0].fills.push_back(fill);
        Fixture fixture { beat };
        fixture.player.start();

        fixture.recorder.run(fixture.player, samplesPerQuarter / 2);
        fixture.player.fillIn();
        fixture.recorder.run(fixture.player, almost(4 * samplesPerBar));

        // Triggered at 0.5, the fill joins mid-bar (playing 1.0 and 2.0) and
        // holds its silent second bar until bar 2
        const auto fillOnsets = fixture.recorder.onsetsOf(firstFillNote);
        REQUIRE( fillOnsets.size() == 2 );
        REQUIRE( fillOnsets[0] == Approx(1 * samplesPerQuarter).margin(1) );
        REQUIRE( fillOnsets[1] == Approx(2 * samplesPerQuarter).margin(1) );
        const auto mainOnsets = fixture.recorder.onsetsOf(firstPartNote);
        const auto afterFill = std::find_if(mainOnsets.begin(), mainOnsets.end(),
            [&](long long t) { return t > fillOnsets.back(); });
        REQUIRE( afterFill != mainOnsets.end() );
        REQUIRE( *afterFill == Approx(2 * samplesPerBar).margin(1) );
    }

    SECTION("A transition is played in full before entering the next part")
    {
        auto twoPart = makeTwoPartBeat();
        auto transition = makeSequence(transitionNote, { 0.0, 1.0, 2.0 });
        transition.bars = 2u;
        twoPart.parts[0].transition = transition;
        Fixture fixture { twoPart };
        fixture.player.start();

        fixture.recorder.run(fixture.player, samplesPerQuarter / 2);
        fixture.player.next();
        fixture.recorder.run(fixture.player, almost(4 * samplesPerBar));

        const auto transitionOnsets = fixture.recorder.onsetsOf(transitionNote);
        REQUIRE( transitionOnsets.size() == 2 );
        REQUIRE( transitionOnsets[0] == Approx(1 * samplesPerQuarter).margin(1) );
        REQUIRE( transitionOnsets[1] == Approx(2 * samplesPerQuarter).margin(1) );
        const auto secondOnsets = fixture.recorder.onsetsOf(secondPartNote);
        REQUIRE( !secondOnsets.empty() );
        REQUIRE( secondOnsets[0] == Approx(2 * samplesPerBar).margin(1) );
    }

    SECTION("Non-dyadic quarters per bar do not skip the first bar after an explicit-length intro")
    {
        beat.signature = { 5, 3 };
        beat.quartersPerBar = 20.0 / 3.0;
        const int nonDyadicBarSamples = static_cast<int>(beat.quartersPerBar * samplesPerQuarter);
        beat.intro = makeSequence(introNote, { 0.0, 1.0 });
        beat.intro->bars = 3u;
        beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0, 2.0 });
        Fixture fixture { beat };
        fixture.player.start();

        fixture.recorder.run(fixture.player, 4 * nonDyadicBarSamples - samplesPerQuarter / 2);
        const auto mainOnsets = fixture.recorder.onsetsOf(firstPartNote);
        REQUIRE( mainOnsets.size() == 2 );
        REQUIRE( mainOnsets[0] == Approx(3 * nonDyadicBarSamples).margin(2) );
        REQUIRE( mainOnsets[1] == Approx(3 * nonDyadicBarSamples + 2 * samplesPerQuarter).margin(2) );
    }
}

TEST_CASE("[Player] Playback is independent of the block size")
{
    auto beat = makeBeat();

    const auto onsetsWithBlockSize = [&beat](int blockSize) {
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, almost(4 * samplesPerBar), blockSize);
        return fixture.recorder.onsetsOf(firstPartNote);
    };

    std::vector<long long> expected;
    for (int quarter = 0; quarter < 16; ++quarter)
        expected.push_back(quarter * samplesPerQuarter);

    // The player rounds quarter positions to integral samples; different
    // block boundaries can move an onset by one sample, but not a beat.
    for (int blockSize : { 32, 256, 1024, samplesPerBar }) {
        const auto onsets = onsetsWithBlockSize(blockSize);
        REQUIRE( onsets.size() == expected.size() );
        for (size_t i = 0; i < expected.size(); ++i)
            REQUIRE( std::abs(onsets[i] - expected[i]) <= 1 );
    }
}

TEST_CASE("[Player] Quarters are stretched over twice as many samples")
{
    // Halving the tempo and doubling the sample rate both double the number
    // of samples a quarter note covers.
    auto beat = makeBeat();
    Fixture fixture { beat };

    SECTION("By halving the tempo")
    {
        fixture.player.setTempo(60.0);
        REQUIRE( fixture.player.getTempo() == 60.0_a );
    }

    SECTION("By doubling the sample rate")
    {
        fixture.player.setSampleRate(2.0 * sampleRate);
    }

    fixture.player.start();
    fixture.recorder.tick(fixture.player, 2 * samplesPerBar);

    const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
    REQUIRE( onsets.size() == 4 );
    REQUIRE( onsets[0] == 0 );
    REQUIRE( onsets[1] == 2 * samplesPerQuarter );
    REQUIRE( onsets[3] == 6 * samplesPerQuarter );
}

TEST_CASE("[Player] Velocities are clamped to the unit range")
{
    auto beat = makeBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0, 1.0 }, 2.0f);
    beat.parts[0].mainLoop.emplace_back(2.0, 0.25, secondPartNote, -1.0f);

    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.recorder.clear();
    fixture.recorder.tick(fixture.player, samplesPerBar);

    for (const auto& event : fixture.recorder.events)
        REQUIRE( (event.velocity >= 0.0f && event.velocity <= 1.0f) );

    REQUIRE( fixture.recorder.countOf(firstPartNote) == 2 );
    for (const auto& event : fixture.recorder.notesOn())
        REQUIRE( event.velocity == 1.0_a );
}

TEST_CASE("[Player] Notes close enough to each other are merged")
{
    auto beat = makeBeat();
    // The second note is 1/100th of a quarter away from the first one, well
    // below the 1/20th merging threshold, while the third one is far away.
    beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0, 0.01, 2.0 });

    Fixture fixture { beat };
    fixture.player.start();
    fixture.recorder.tick(fixture.player, samplesPerBar);

    const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
    REQUIRE( onsets.size() == 2 );
    REQUIRE( onsets[0] == 0 );
    REQUIRE( onsets[1] == 2 * samplesPerQuarter );
}

TEST_CASE("[Player] Flams and accents are not merged away")
{
    auto beat = makeBeat();
    const auto onsetVelocities = [](const Fixture& fixture, uint8_t number) {
        std::vector<float> velocities;
        for (const auto& event : fixture.recorder.notesOn())
            if (event.number == number)
                velocities.push_back(event.velocity);
        return velocities;
    };

    SECTION("A grace note keeps the hit it leads to")
    {
        beat.parts[0].mainLoop = Sequence { { 0.0, 0.1, 36, 0.8f }, { 0.97, 0.03, 38, 0.3f }, { 1.0, 0.5, 38, 1.0f } };
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, almost(samplesPerBar));
        REQUIRE( onsetVelocities(fixture, 38) == std::vector<float> { 0.3f, 1.0f } );

        // The note-off of the grace note comes before the main hit
        std::vector<float> snare;
        for (const auto& event : fixture.recorder.events)
            if (event.number == 38)
                snare.push_back(event.velocity);
        REQUIRE( snare == std::vector<float> { 0.3f, 0.0f, 1.0f, 0.0f } );
    }

    SECTION("Hits doubled by a loop are merged")
    {
        beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0, 2.0, 3.97 });
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, samplesPerBar + samplesPerQuarter);
        REQUIRE( fixture.recorder.onsetsOf(firstPartNote).size() == 3 );
    }

    SECTION("An accent is played even if a loop doubles it")
    {
        beat.parts[0].mainLoop = Sequence { { 0.0, 0.1, 36, 1.0f }, { 3.97, 0.02, 36, 0.3f } };
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, samplesPerBar + samplesPerQuarter);
        REQUIRE( onsetVelocities(fixture, 36) == std::vector<float> { 1.0f, 0.3f, 1.0f } );
    }
}

TEST_CASE("[Player] Entering sequences with an explicit length")
{
    const int blockSize = GENERATE(64, 256, 1000, 1024);
    CAPTURE( blockSize );
    auto beat = makeBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0 });
    beat.parts[0].mainLoop.bars = 2u;
    // Onsets may fall a sample or so early depending on how the position rounds
    const auto playedAt = [](const std::vector<long long>& onsets, std::initializer_list<double> times) {
        return std::equal(onsets.begin(), onsets.end(), times.begin(), times.end(),
            [](long long onset, double time) { return onset == Approx(time * samplesPerQuarter).margin(2); });
    };
    const auto noNoteInThePast = [](const Fixture& fixture) {
        return std::is_sorted(fixture.recorder.events.begin(), fixture.recorder.events.end(),
            [](const auto& lhs, const auto& rhs) { return lhs.time < rhs.time; });
    };

    SECTION("An ending starts on the next bar line")
    {
        beat.ending = makeSequence(endingNote, { 0.0, 1.0, 4.0 });
        beat.ending->bars = 2u;
        Fixture fixture { beat };
        fixture.player.start();
        const double request = GENERATE(0.5, 2.1, 3.6);
        CAPTURE( request );
        fixture.recorder.run(fixture.player, static_cast<int>(request * samplesPerQuarter), blockSize);
        fixture.player.stop();
        fixture.recorder.run(fixture.player, 4 * samplesPerBar, blockSize);
        REQUIRE( playedAt(fixture.recorder.onsetsOf(firstPartNote), { 0, 1, 2, 3 }) );
        REQUIRE( playedAt(fixture.recorder.onsetsOf(endingNote), { 4, 5, 8 }) );
        REQUIRE( !fixture.player.isPlaying() );
    }

    SECTION("An ending asked for right on a bar line starts at once")
    {
        beat.ending = makeSequence(endingNote, { 0.0, 1.0 });
        beat.ending->bars = 1u;
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, samplesPerBar, blockSize);
        fixture.player.stop();
        fixture.recorder.run(fixture.player, 2 * samplesPerBar, blockSize);
        // The loop's own downbeat may have been played already
        REQUIRE( fixture.recorder.countOf(firstPartNote) <= 5 );
        REQUIRE( playedAt(fixture.recorder.onsetsOf(endingNote), { 4, 5 }) );
    }

    SECTION("An ending holding a single late hit is played")
    {
        beat.ending = makeSequence(endingNote, { 3.5 });
        beat.ending->bars = 1u;
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, samplesPerQuarter + 2400, blockSize);
        fixture.player.stop();
        fixture.recorder.run(fixture.player, 3 * samplesPerBar, blockSize);
        REQUIRE( playedAt(fixture.recorder.onsetsOf(endingNote), { 3.5 }) );
        REQUIRE( playedAt(fixture.recorder.onsetsOf(firstPartNote), { 0, 1, 2, 3 }) );
    }

    SECTION("A fill asked for late waits for the next bar and keeps its downbeat")
    {
        beat.parts[0].fills.push_back(makeSequence(firstFillNote, { 0.0, 1.0, 2.0, 3.0 }));
        beat.parts[0].fills[0].bars = 1u;
        Fixture fixture { beat };
        fixture.player.start();
        // Within a loop, and right before it wraps around
        const int bar = GENERATE(0, 1);
        CAPTURE( bar );
        fixture.recorder.run(fixture.player, bar * samplesPerBar + 86400, blockSize);
        fixture.player.fillIn();
        fixture.recorder.run(fixture.player, 2 * samplesPerBar, blockSize);
        const double start = 4.0 * (bar + 1);
        REQUIRE( playedAt(fixture.recorder.onsetsOf(firstFillNote), { start, start + 1, start + 2, start + 3 }) );
        const auto mainOnsets = fixture.recorder.onsetsOf(firstPartNote);
        REQUIRE( std::none_of(mainOnsets.begin(), mainOnsets.end(), [start](long long time) {
            return time > start * samplesPerQuarter - 2 && time < (start + 4) * samplesPerQuarter - 2;
        }) );
    }

    SECTION("A fill asked for early joins in at the same place in the bar")
    {
        beat.parts[0].fills.push_back(makeSequence(firstFillNote, { 0.0, 1.0, 2.0, 3.0 }));
        beat.parts[0].fills[0].bars = 1u;
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, samplesPerQuarter + 2400, blockSize);
        fixture.player.fillIn();
        fixture.recorder.run(fixture.player, samplesPerBar, blockSize);
        REQUIRE( playedAt(fixture.recorder.onsetsOf(firstFillNote), { 2, 3 }) );
        REQUIRE( playedAt(fixture.recorder.onsetsOf(firstPartNote), { 0, 1, 4, 5 }) );
    }

    SECTION("A fill holding a single late hit does not disrupt the main loop")
    {
        beat.parts[0].fills.push_back(makeSequence(firstFillNote, { 3.5 }));
        beat.parts[0].fills[0].bars = 1u;
        Fixture fixture { beat };
        fixture.player.start();
        fixture.recorder.run(fixture.player, samplesPerQuarter + 2400, blockSize);
        fixture.player.fillIn();
        fixture.recorder.run(fixture.player, samplesPerBar, blockSize);
        REQUIRE( noNoteInThePast(fixture) );
        REQUIRE( playedAt(fixture.recorder.onsetsOf(firstFillNote), { 3.5 }) );
        REQUIRE( playedAt(fixture.recorder.onsetsOf(firstPartNote), { 0, 1, 2, 3, 4, 5 }) );
    }

    SECTION("The main loop goes on up to the first hit of a fill starting late")
    {
        // One bar, or two with a silent one that is left out
        const double silence = GENERATE(0.0, 4.0);
        CAPTURE( silence );
        beat.parts[0].fills.push_back(makeSequence(firstFillNote, { silence + 1.0, silence + 2.0, silence + 3.0 }));
        beat.parts[0].fills[0].bars = silence > 0.0 ? 2u : 1u;
        Fixture fixture { beat };
        fixture.player.start();

        SECTION("Asked for at the end of the previous bar")
        {
            fixture.recorder.run(fixture.player, 86400, blockSize);
            fixture.player.fillIn();
            fixture.recorder.run(fixture.player, almost(2 * samplesPerBar), blockSize);
            REQUIRE( playedAt(fixture.recorder.onsetsOf(firstFillNote), { 5, 6, 7 }) );
            REQUIRE( playedAt(fixture.recorder.onsetsOf(firstPartNote), { 0, 1, 2, 3, 4, 8, 9, 10, 11 }) );
        }

        SECTION("Asked for within the silence")
        {
            fixture.recorder.run(fixture.player, samplesPerQuarter / 2, blockSize);
            fixture.player.fillIn();
            fixture.recorder.run(fixture.player, samplesPerBar, blockSize);
            REQUIRE( playedAt(fixture.recorder.onsetsOf(firstFillNote), { 1, 2, 3 }) );
            REQUIRE( playedAt(fixture.recorder.onsetsOf(firstPartNote), { 0, 4 }) );
        }

        SECTION("Asked for once it has begun")
        {
            fixture.recorder.run(fixture.player, samplesPerQuarter * 3 / 2, blockSize);
            fixture.player.fillIn();
            fixture.recorder.run(fixture.player, 3 * samplesPerQuarter, blockSize);
            REQUIRE( playedAt(fixture.recorder.onsetsOf(firstFillNote), { 2, 3 }) );
            REQUIRE( playedAt(fixture.recorder.onsetsOf(firstPartNote), { 0, 1, 4 }) );
        }
    }
}

TEST_CASE("[Player] Intros are played once")
{
    auto beat = makeBeat();
    beat.intro = makeSequence(introNote, { 0.0, 1.0, 2.0 });

    Fixture fixture { beat };
    fixture.startAndSettle();
    REQUIRE( fixture.player.getState() == Player::State::Intro );
    REQUIRE( fixture.player.getCurrentSequence() == &*beat.intro );

    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.player.getCurrentSequence() == &beat.parts[0].mainLoop );
    REQUIRE( fixture.recorder.countOf(introNote) == 3 );
    REQUIRE( fixture.recorder.heard(firstPartNote) );
}

TEST_CASE("[Player] Stopping resets the transport")
{
    auto beat = makeBeat();
    const bool withEnding = GENERATE(true, false);
    CAPTURE( withEnding );
    if (withEnding)
        beat.ending = makeSequence(endingNote, { 0.0, 1.0, 2.0, 3.0 });

    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.recorder.run(fixture.player, samplesPerBar / 2);

    REQUIRE( fixture.player.stop() );
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Ending );

    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Stopped );
    REQUIRE( !fixture.player.isPlaying() );
    REQUIRE( fixture.player.getPartIndex() == 0 );
    REQUIRE( fixture.player.getFillIndex() == 0 );
    REQUIRE( fixture.recorder.heard(endingNote) == withEnding );

    // Nothing plays any more once stopped
    const auto eventCount = fixture.recorder.events.size();
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.recorder.events.size() == eventCount );
}

TEST_CASE("[Player] Stopping a stopped player is a no-op")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    fixture.player.stop();
    fixture.recorder.run(fixture.player, samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Stopped );
    REQUIRE( fixture.recorder.events.empty() );
}

TEST_CASE("[Player] Fill-ins go back to the main loop")
{
    auto beat = makeBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));

    Fixture fixture { beat };
    fixture.startAndSettle();
    REQUIRE( fixture.player.getFillIndex() == 0 );

    REQUIRE( fixture.player.fillIn() );
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Fill );
    // The fill index already points at the fill to use next time
    REQUIRE( fixture.player.getFillIndex() == 0 );

    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.recorder.heard(firstFillNote) );
    REQUIRE( fixture.recorder.heard(firstPartNote) );
    REQUIRE( fixture.player.getCurrentSequence() == &beat.parts[0].mainLoop );
}

TEST_CASE("[Player] A loop with a single downbeat lasts a bar")
{
    auto beat = makeBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0 });

    Fixture fixture { beat };
    fixture.player.start();
    fixture.recorder.run(fixture.player, almost(3 * samplesPerBar));

    const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
    REQUIRE( onsets.size() == 3 );
    for (int bar = 0; bar < 3; ++bar)
        REQUIRE( std::abs(onsets[bar] - bar * samplesPerBar) <= 1 );
}

TEST_CASE("[Player] The main loop restarts on the bar after a fill or an intro")
{
    struct Ending {
        std::vector<double> timestamps;
        int bars;
        double firstOnset; // in the main loop
    };
    const auto ending = GENERATE(
        Ending { { 0.0, 1.0, 2.0, 3.0 }, 1, 0.0 }, // No final hit
        Ending { { 0.0, 1.0, 2.0, 3.0, 4.0 }, 1, 0.0 }, // Final hit on the bar line
        Ending { { 0.0, 1.0, 2.0, 3.0, 4.01 }, 1, 1.0 }, // Late hit, replacing the downbeat
        Ending { { 0.0, 1.0, 2.0, 3.0, 4.25 }, 2, 0.0 }, // Early bar-2 tag, not a closing hit
        Ending { { 0.0, 1.0, 2.0, 3.0, 5.0 }, 2, 0.0 }); // The second bar is almost empty
    const int blockSize = GENERATE(64, 256, 1000);
    const bool asIntro = GENERATE(true, false);
    CAPTURE( ending.timestamps, blockSize, asIntro );

    // A two bar loop, with a different note in each bar
    auto beat = makeBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote, { 0.0, 1.0, 2.0, 3.0, 3.75 });
    for (const auto& note : makeSequence(secondPartNote, { 4.0, 5.0, 6.0, 7.0 }))
        beat.parts[0].mainLoop.push_back(note);

    Sequence sequence;
    for (double timestamp : ending.timestamps)
        sequence.emplace_back(timestamp, 0.25, firstFillNote, 0.8f);
    if (asIntro)
        beat.intro = sequence;
    else
        beat.parts[0].fills.push_back(sequence);

    Fixture fixture { beat };
    fixture.player.start();
    int startBar { 0 };
    if (!asIntro) {
        // Trigger the fill at the end of the loop, to start on the next bar
        startBar = 2;
        fixture.recorder.run(fixture.player, almost(2 * samplesPerBar), blockSize);
        fixture.recorder.clear();
        fixture.player.fillIn();
    }
    fixture.recorder.run(fixture.player, 4 * samplesPerBar, blockSize);
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.recorder.heard(firstFillNote) );

    // Nothing from the loop is heard until the end of the fill, starting from
    // the downbeat of the fill.
    const auto resumesAt = [&](uint8_t number) {
        for (long long time : fixture.recorder.onsetsOf(number))
            if (time >= startBar * samplesPerBar - 1)
                return time;
        return -1LL;
    };
    const long long loopStart = static_cast<long long>(startBar + ending.bars) * samplesPerBar;
    const auto firstOnset = static_cast<long long>(ending.firstOnset * samplesPerQuarter);
    REQUIRE( std::abs(resumesAt(firstPartNote) - loopStart - firstOnset) <= 1 );
    REQUIRE( std::abs(resumesAt(secondPartNote) - loopStart - samplesPerBar) <= 1 );
}

TEST_CASE("[Player] Fills are cycled through in order")
{
    auto beat = makeBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));
    beat.parts[0].fills.push_back(makeFill(secondFillNote));

    Fixture fixture { beat };
    fixture.startAndSettle();

    fixture.player.fillIn();
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getFillIndex() == 0 );
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    // Outside of a fill, this is the next one
    REQUIRE( fixture.player.getFillIndex() == 1 );
    REQUIRE( fixture.recorder.heard(firstFillNote) );
    REQUIRE( !fixture.recorder.heard(secondFillNote) );

    fixture.player.fillIn();
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getFillIndex() == 1 );
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    // Wraps back around to the first fill
    REQUIRE( fixture.player.getFillIndex() == 0 );
    REQUIRE( fixture.recorder.heard(secondFillNote) );
}

TEST_CASE("[Player] Breaks")
{
    constexpr uint8_t breakNote { 57 };
    auto beat = makeBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));
    beat.parts[0].fills.push_back(makeFill(secondFillNote));

    SECTION("Without one, asking for a break does nothing")
    {
        Fixture fixture { beat };
        fixture.startAndSettle();
        fixture.player.playBreak();
        fixture.recorder.run(fixture.player, 2 * samplesPerBar);
        REQUIRE( fixture.player.getState() == Player::State::Playing );
        REQUIRE( fixture.recorder.notesOn().size() == fixture.recorder.countOf(firstPartNote) );
    }

    SECTION("A break goes back to the main loop and leaves the fills alone")
    {
        beat.breakFill = makeSequence(breakNote, { 0.0, 1.0, 2.0, 3.0 });
        beat.breakFill->bars = 1u;
        Fixture fixture { beat };
        fixture.startAndSettle();
        fixture.recorder.run(fixture.player, samplesPerQuarter / 2);
        fixture.player.playBreak();
        fixture.recorder.tick(fixture.player, 64);
        REQUIRE( fixture.player.getState() == Player::State::Fill );
        REQUIRE( fixture.player.getFillIndex() == 0 );

        fixture.recorder.run(fixture.player, samplesPerBar);
        REQUIRE( fixture.player.getState() == Player::State::Playing );
        REQUIRE( fixture.recorder.countOf(breakNote) == 3 );

        // The fills are cycled through without the break
        fixture.player.fillIn();
        fixture.recorder.run(fixture.player, 2 * samplesPerBar);
        fixture.player.fillIn();
        fixture.recorder.run(fixture.player, 2 * samplesPerBar);
        REQUIRE( fixture.recorder.heard(firstFillNote) );
        REQUIRE( fixture.recorder.heard(secondFillNote) );
        REQUIRE( fixture.recorder.countOf(breakNote) == 3 );
    }

    SECTION("Changing parts during a break")
    {
        addPart(beat, "Second", secondPartNote);
        beat.breakFill = makeSequence(breakNote, { 0.0, 1.0, 2.0, 3.0 });
        beat.breakFill->bars = 1u;
        Fixture fixture { beat };
        fixture.startAndSettle();
        fixture.recorder.run(fixture.player, samplesPerQuarter / 2);
        fixture.player.playBreak();
        fixture.recorder.run(fixture.player, samplesPerQuarter);
        fixture.player.next();
        fixture.recorder.run(fixture.player, samplesPerBar);
        REQUIRE( fixture.recorder.countOf(breakNote) == 3 );
        REQUIRE( fixture.recorder.onsetsOf(firstPartNote).size() == 1 );
        REQUIRE( fixture.recorder.heard(secondPartNote) );
    }
}

TEST_CASE("[Player] Filling in on a part without fills does nothing")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    fixture.startAndSettle();

    fixture.player.fillIn();
    fixture.recorder.run(fixture.player, 2 * samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.player.getFillIndex() == 0 );
}

TEST_CASE("[Player] Filling in is ignored unless playing")
{
    auto beat = makeBeat();
    beat.intro = makeSequence(introNote, { 0.0, 1.0, 2.0 });
    beat.parts[0].fills.push_back(makeFill(firstFillNote));

    Fixture fixture { beat };

    SECTION("While stopped")
    {
        fixture.player.fillIn();
        fixture.recorder.run(fixture.player, samplesPerBar);
        REQUIRE( fixture.player.getState() == Player::State::Stopped );
        REQUIRE( fixture.recorder.events.empty() );
    }

    SECTION("During the intro")
    {
        fixture.startAndSettle();
        REQUIRE( fixture.player.getState() == Player::State::Intro );
        fixture.player.fillIn();
        fixture.recorder.tick(fixture.player, 64);
        REQUIRE( fixture.player.getState() == Player::State::Intro );
        REQUIRE( fixture.player.getFillIndex() == 0 );
    }
}

TEST_CASE("[Player] Moving to the next part")
{
    auto beat = makeTwoPartBeat();

    Fixture fixture { beat };
    fixture.startAndSettle();
    REQUIRE( fixture.player.getPartIndex() == 0 );

    REQUIRE( fixture.player.next() );
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Next );
    REQUIRE( fixture.player.getPartIndex() == 1 );
    REQUIRE( std::string(fixture.player.getCurrentPartName()) == "Second" );

    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.player.getCurrentSequence() == &beat.parts[1].mainLoop );
    REQUIRE( fixture.recorder.heard(secondPartNote) );

    // The first part is not heard from again
    fixture.recorder.clear();
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( !fixture.recorder.heard(firstPartNote) );
    REQUIRE( fixture.recorder.countOf(secondPartNote) == 16 );
}

TEST_CASE("[Player] The part index wraps around")
{
    auto beat = makeTwoPartBeat();

    Fixture fixture { beat };
    fixture.startAndSettle();

    fixture.player.next();
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getPartIndex() == 1 );

    fixture.player.next();
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getPartIndex() == 0 );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] Transitions are played when changing parts")
{
    auto beat = makeTwoPartBeat();
    beat.parts[0].transition = makeFill(transitionNote);

    Fixture fixture { beat };
    fixture.startAndSettle();

    fixture.player.next();
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.recorder.heard(transitionNote) );
    REQUIRE( fixture.recorder.heard(secondPartNote) );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] Moving to the next part is ignored unless playing")
{
    auto beat = makeTwoPartBeat();

    Fixture fixture { beat };
    fixture.player.next();
    fixture.recorder.run(fixture.player, samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Stopped );
    REQUIRE( fixture.player.getPartIndex() == 0 );
}

TEST_CASE("[Player] A single part loops back onto itself")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    fixture.startAndSettle();

    fixture.player.next();
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getPartIndex() == 0 );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.recorder.heard(firstPartNote) );
}

TEST_CASE("[Player] allOff resets the transport")
{
    auto beat = makeBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));

    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.player.fillIn();
    fixture.recorder.run(fixture.player, samplesPerBar);

    fixture.player.allOff();
    REQUIRE( fixture.player.getState() == Player::State::Stopped );
    REQUIRE( !fixture.player.isPlaying() );
    REQUIRE( fixture.player.getPartIndex() == 0 );
    REQUIRE( fixture.player.getFillIndex() == 0 );
    REQUIRE( fixture.player.getSequencePosition() == 0.0_a );
    REQUIRE( fixture.player.getCurrentSequence() == nullptr );

    fixture.recorder.clear();
    fixture.recorder.run(fixture.player, 2 * samplesPerBar);
    REQUIRE( fixture.recorder.events.empty() );

    // And the player can be restarted afterwards
    fixture.startAndSettle();
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] Loading a new beat resets the transport")
{
    auto first = makeBeat();
    auto second = makeBeat();
    second.parts[0].name = "Other";
    second.parts[0].mainLoop = makeLoop(secondPartNote);
    second.bpm = 140.0f;

    Fixture fixture { first };
    fixture.startAndSettle();
    fixture.recorder.run(fixture.player, samplesPerBar);

    REQUIRE( fixture.player.loadBeatDescription(second) );
    REQUIRE( fixture.player.getState() == Player::State::Stopped );
    REQUIRE( fixture.player.getTempo() == 140.0_a );
    REQUIRE( fixture.player.getBeatDescription() == &second );
    REQUIRE( std::string(fixture.player.getCurrentPartName()) == "Other" );

    fixture.startAndSettle();
    fixture.recorder.clear();
    fixture.recorder.run(fixture.player, 2 * samplesPerBar);
    REQUIRE( fixture.recorder.heard(secondPartNote) );
    REQUIRE( !fixture.recorder.heard(firstPartNote) );
}

TEST_CASE("[Player] The sequence position tracks the bar")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    fixture.startAndSettle();

    fixture.recorder.run(fixture.player, samplesPerQuarter * 2);
    const auto position = fixture.player.getSequencePosition();
    REQUIRE( position > 1.5 );
    REQUIRE( position < 2.5 );
    REQUIRE( fixture.player.getBarPosition() == Approx(position).margin(1e-9) );

    // The bar position stays inside the bar as the loop wraps around
    for (int bar = 0; bar < 4; ++bar) {
        fixture.recorder.run(fixture.player, samplesPerBar);
        REQUIRE( fixture.player.getBarPosition() >= 0.0 );
        REQUIRE( fixture.player.getBarPosition() < 4.0 );
    }
}

TEST_CASE("[Player] The bar position counts the beats of the time signature")
{
    auto beat = makeBeat();
    beat.quartersPerBar = 3.0;
    beat.signature = { 6, 8 };
    Fixture fixture { beat };
    fixture.startAndSettle();

    fixture.recorder.run(fixture.player, samplesPerQuarter * 2);
    const auto position = fixture.player.getSequencePosition();
    REQUIRE( position > 1.5 );
    REQUIRE( position < 2.5 );
    REQUIRE( fixture.player.getBarPosition() == Approx(2.0 * position).margin(1e-9) );
}

TEST_CASE("[Player] Suspending the callback freezes the transport")
{
    auto beat = makeBeat();
    Fixture fixture { beat };
    fixture.startAndSettle();
    const auto position = fixture.player.getSequencePosition();

    fixture.player.suspendCallback();
    fixture.recorder.clear();
    fixture.recorder.run(fixture.player, 2 * samplesPerBar);
    REQUIRE( fixture.recorder.events.empty() );
    REQUIRE( fixture.player.getSequencePosition() == Approx(position) );
    fixture.player.resumeCallback();

    fixture.recorder.run(fixture.player, samplesPerBar);
    REQUIRE( fixture.recorder.countOf(firstPartNote) == 4 );
}

TEST_CASE("[Player] The message queue is bounded")
{
    auto beat = makeBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));
    Fixture fixture { beat };
    fixture.startAndSettle();

    int accepted = 0;
    for (int i = 0; i < 128; ++i)
        if (fixture.player.fillIn())
            accepted++;

    // Excess messages are dropped rather than blocking the caller
    REQUIRE( accepted > 0 );
    REQUIRE( accepted < 128 );

    // And the player still behaves afterwards
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.isPlaying() );
}

TEST_CASE("[Player] Multi-bar sequences")
{
    auto beat = makeBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote,
        { 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0 });

    Fixture fixture { beat };
    fixture.player.start();

    // Two bars worth of samples covers exactly one pass of the loop
    fixture.recorder.tick(fixture.player, 2 * samplesPerBar);
    const auto onsets = fixture.recorder.onsetsOf(firstPartNote);
    REQUIRE( onsets.size() == 8 );
    REQUIRE( onsets[7] == 7 * samplesPerQuarter );

    fixture.recorder.run(fixture.player, almost(6 * samplesPerBar));
    REQUIRE( fixture.recorder.countOf(firstPartNote) == 32 );
}

TEST_CASE("[Player] Odd time signatures")
{
    auto beat = makeBeat();
    beat.quartersPerBar = 3.5;
    beat.signature = { 7, 8 };
    beat.parts[0].mainLoop = makeSequence(firstPartNote,
        { 0.0, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0 });

    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.recorder.clear();

    // Four bars of 3.5 quarters
    fixture.recorder.run(fixture.player, 14 * samplesPerQuarter);
    REQUIRE( fixture.recorder.countOf(firstPartNote) == 28 );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] Stopping while a fill is queued")
{
    auto beat = makeBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));
    beat.ending = makeSequence(endingNote, { 0.0, 1.0, 2.0, 3.0 });

    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.player.fillIn();
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Fill );

    // The queued fill is dropped in favour of the ending
    fixture.player.stop();
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Ending );

    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Stopped );
    REQUIRE( fixture.recorder.heard(endingNote) );
}

TEST_CASE("[Player] A queued fill is replaced by the transition")
{
    auto beat = makeTwoPartBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));
    beat.parts[0].transition = makeFill(transitionNote);

    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.player.fillIn();
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Fill );

    fixture.player.next();
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Next );
    REQUIRE( fixture.player.getPartIndex() == 1 );
    // Queueing a part change resets the fill rotation
    REQUIRE( fixture.player.getFillIndex() == 0 );

    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.recorder.heard(transitionNote) );
    REQUIRE( !fixture.recorder.heard(firstFillNote) );
    REQUIRE( fixture.recorder.heard(secondPartNote) );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] Changing parts while the fill is already playing")
{
    auto beat = makeTwoPartBeat();
    beat.parts[0].fills.push_back(makeFill(firstFillNote));

    Fixture fixture { beat };
    fixture.startAndSettle();
    fixture.player.fillIn();
    runUntil(fixture, [&] {
        return fixture.player.getCurrentSequence() == &beat.parts[0].fills[0];
    });
    REQUIRE( fixture.player.getState() == Player::State::Fill );

    fixture.player.next();
    fixture.recorder.tick(fixture.player, 64);
    REQUIRE( fixture.player.getState() == Player::State::Next );
    REQUIRE( fixture.player.getPartIndex() == 1 );

    fixture.recorder.run(fixture.player, 4 * samplesPerBar);
    REQUIRE( fixture.player.getState() == Player::State::Playing );
    REQUIRE( fixture.player.getCurrentSequence() == &beat.parts[1].mainLoop );
    REQUIRE( fixture.recorder.heard(secondPartNote) );
}

TEST_CASE("[Player] A fill with a pickup asked for late in the bar starts at once")
{
    auto beat = makeBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote,
        { 0.0, 1.0, 2.0, 3.0, 3.6, 3.8 });
    // The fill only starts on the last half beat, just like the point at
    // which it is asked for
    beat.parts[0].fills.push_back(makeSequence(firstFillNote, { 3.5, 3.75 }));

    Fixture fixture { beat };
    fixture.startAndSettle();
    runUntil(fixture, [&] { return fixture.player.getSequencePosition() > 3.55; });

    const auto requestedAt = fixture.recorder.elapsed;
    fixture.player.fillIn();
    fixture.recorder.clear();
    fixture.recorder.tick(fixture.player, 64);

    fixture.recorder.run(fixture.player, 2 * samplesPerBar);
    const auto onsets = fixture.recorder.onsetsOf(firstFillNote);
    REQUIRE( !onsets.empty() );
    // The 3.75 pickup is still ahead of the request; it must play before
    // the current bar ends, rather than waiting for another loop.
    REQUIRE( onsets.front() >= requestedAt );
    REQUIRE( onsets.front() < requestedAt + samplesPerQuarter / 2 );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] Sequences without an explicit length are heard from their first hit")
{
    const int blockSize = GENERATE(64, 256, 1000, 2048);
    enum class Kind { Fill, Transition, Break, Ending };
    const auto kind = GENERATE(Kind::Fill, Kind::Transition, Kind::Break, Kind::Ending);
    CAPTURE( blockSize, static_cast<int>(kind) );

    // The first hits come on top of the ones of the loop, or before or after them
    constexpr uint8_t crashNote { 57 };
    struct Entry {
        double firstHit;
        double request;
        double expected; // when the first hit is played
    };
    const auto entry = GENERATE(
        Entry { 0.0, 3.5, 4.0 }, // Late in the first bar, waiting for the next
        Entry { 0.0, 7.5, 8.0 }, // Same, with the loop wrapping around
        Entry { 0.0063, 7.5, 8.0063 }, // Slightly after the bar line
        Entry { 2.0, 1.1, 2.0 }, // Later in the current bar
        Entry { 2.0, 7.5, 10.0 }, // In the next bar
        Entry { 3.5, 3.4, 3.5 }, // A pickup still ahead
        Entry { 3.5, 7.4, 7.5 });
    CAPTURE( entry.firstHit, entry.request );

    auto beat = makeTwoPartBeat();
    beat.parts[0].mainLoop = makeSequence(firstPartNote,
        { 0.0, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5, 4.0, 4.5, 5.0, 5.5, 6.0, 6.5, 7.0, 7.5 });
    auto sequence = makeSequence(firstFillNote, { entry.firstHit });
    sequence.emplace_back(entry.firstHit, 0.25, crashNote, 0.8f);
    sequence.emplace_back(5.0, 0.25, firstFillNote, 0.8f);
    beat.parts[0].fills.push_back(sequence);
    beat.parts[0].transition = sequence;
    beat.breakFill = sequence;
    beat.ending = sequence;

    Fixture fixture { beat };
    fixture.player.start();
    fixture.recorder.run(fixture.player, static_cast<int>(entry.request * samplesPerQuarter), blockSize);
    switch (kind) {
    case Kind::Fill:
        fixture.player.fillIn();
        break;
    case Kind::Transition:
        fixture.player.next();
        break;
    case Kind::Break:
        fixture.player.playBreak();
        break;
    case Kind::Ending:
        fixture.player.stop();
        break;
    }
    const double sequenceStart = entry.expected - entry.firstHit;
    fixture.recorder.run(fixture.player, 3 * samplesPerBar, blockSize);

    const auto crashes = fixture.recorder.onsetsOf(crashNote);
    REQUIRE( crashes.size() == 1 );
    REQUIRE( crashes[0] == Approx(entry.expected * samplesPerQuarter).margin(2) );
    const auto onsets = fixture.recorder.onsetsOf(firstFillNote);
    REQUIRE( onsets.size() == 2 );
    REQUIRE( onsets[0] == crashes[0] );
    REQUIRE( onsets[1] == Approx((sequenceStart + 5.0) * samplesPerQuarter).margin(2) );

    // The loop plays up to the first hit, and leaves it alone
    const auto loopOnsets = fixture.recorder.onsetsOf(firstPartNote);
    const auto loopHitsBefore = std::count_if(loopOnsets.begin(), loopOnsets.end(),
        [&](long long time) { return time < crashes[0] - 2; });
    REQUIRE( loopHitsBefore == static_cast<long>(std::ceil(entry.expected / 0.5)) );
    REQUIRE( std::none_of(loopOnsets.begin(), loopOnsets.end(),
        [&](long long time) { return time >= crashes[0] - 2 && time <= onsets[1]; }) );
}

TEST_CASE("[Player] A fill that is all pickup is not skipped when asked for early")
{
    auto beat = makeBeat();
    beat.parts[0].fills.push_back(makeSequence(firstFillNote, { 3.5, 3.75 }));

    Fixture fixture { beat };
    fixture.player.start();
    fixture.recorder.run(fixture.player, samplesPerQuarter + 2400);
    fixture.player.fillIn();
    fixture.recorder.run(fixture.player, 2 * samplesPerBar);
    const auto onsets = fixture.recorder.onsetsOf(firstFillNote);
    REQUIRE( onsets.size() == 2 );
    REQUIRE( onsets[0] == Approx(3.5 * samplesPerQuarter).margin(2) );
    REQUIRE( onsets[1] == Approx(3.75 * samplesPerQuarter).margin(2) );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] A fill with a pickup asked for early skips its pickup notes")
{
    auto beat = makeBeat();
    // A two bar fill whose first bar is only a pickup
    beat.parts[0].fills.push_back(makeSequence(firstFillNote,
        { 3.5, 3.75, 4.0, 5.0, 6.0, 7.0 }));

    Fixture fixture { beat };
    fixture.startAndSettle();
    REQUIRE( fixture.player.getSequencePosition() < 1.0 );

    fixture.player.fillIn();
    fixture.recorder.tick(fixture.player, 64);
    // The player advances the fill's position by one bar immediately,
    // skipping notes at 3.5 and 3.75. Its first audible note is at 5.0,
    // one quarter after the downbeat (not a bar of silence).
    fixture.recorder.clear();

    fixture.recorder.run(fixture.player, 3 * samplesPerBar);
    const auto onsets = fixture.recorder.onsetsOf(firstFillNote);
    REQUIRE( !onsets.empty() );
    REQUIRE( onsets.front() == Approx(samplesPerQuarter).margin(2) );
    REQUIRE( fixture.player.getState() == Player::State::Playing );
}

TEST_CASE("[Player] allOff discards pending note offs")
{
    auto first = makeBeat();
    first.parts[0].mainLoop = Sequence { Note { 0.0, 2.0, firstPartNote, 0.8f } };

    auto second = makeBeat();
    second.parts[0].mainLoop = makeLoop(secondPartNote);

    Fixture fixture { first };
    fixture.player.start();
    // Run half a quarter note so the note-on fired while its note-off is still deferred
    fixture.recorder.run(fixture.player, samplesPerQuarter / 2);
    REQUIRE( fixture.recorder.countOf(firstPartNote) == 1 );

    fixture.player.allOff();
    REQUIRE( fixture.player.loadBeatDescription(second) );

    fixture.recorder.clear();
    fixture.player.start();
    fixture.recorder.run(fixture.player, 2 * samplesPerBar);

    const auto hasFirstNoteEvent = std::any_of(
        fixture.recorder.events.begin(),
        fixture.recorder.events.end(),
        [](const Recorder::Event& event) { return event.number == firstPartNote; });
    REQUIRE( !hasFirstNoteEvent );
    REQUIRE( fixture.recorder.heard(secondPartNote) );
}

TEST_CASE("[Player] Ending trailing note offs still fire after stopping")
{
    auto beat = makeBeat();
    beat.ending = Sequence { Note { 3.5, 1.0, endingNote, 0.8f } };
    beat.ending->bars = 1;

    Fixture fixture { beat };
    fixture.startAndSettle();
    REQUIRE( fixture.player.stop() );
    fixture.recorder.clear();
    fixture.recorder.run(fixture.player, 4 * samplesPerBar);

    REQUIRE( fixture.player.getState() == Player::State::Stopped );

    int noteOns { 0 };
    int noteOffs { 0 };
    for (const auto& event : fixture.recorder.events) {
        if (event.number != endingNote)
            continue;

        if (event.velocity > 0.0f)
            ++noteOns;
        else
            ++noteOffs;
    }

    REQUIRE( noteOns == 1 );
    REQUIRE( noteOffs == 1 );
}
