// The busyness, the intensity and the tightness
#include "Performer.h"
#include "Player.h"
#include "VariedBeat.h"
#include "batteur.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace batteur;
using batteur_render::PerformanceOptions;
using batteur_render::PerformedNote;
using batteur_render::perform;

namespace {

std::vector<VariedBeat> loadBundledBeats()
{
    std::vector<VariedBeat> beats;
    for (const auto& entry : fs::directory_iterator("beats")) {
        if (entry.path().extension() != ".json")
            continue;

        std::error_code error;
        const auto beat = BeatDescription::buildFromFile(entry.path(), error);
        REQUIRE( beat );
        beats.emplace_back(*beat);
    }
    return beats;
}

std::string beatFile(const std::string& notes, const std::string& more = {})
{
    return R"({ "name": "Test", "bpm": 100, )" + more + R"("parts": [ { "sequence": { "notes": [)" + notes + "] } } ] }";
}

VariedBeat loadBeat(const std::string& notes, const std::string& more = {})
{
    std::error_code error;
    auto beat = BeatDescription::buildFromString("test.json", beatFile(notes, more), error);
    REQUIRE( beat );
    return VariedBeat { *beat };
}

int countHits(const VariedSequence& loop, float busyness, int number = -1)
{
    const auto notes = loop.variation({ busyness });
    return static_cast<int>(std::count_if(notes.begin(), notes.end(),
        [=](const Note& note) { return number < 0 || note.number == number; }));
}

/// Velocities of the note-ons over some time
std::vector<float> play(Player& player, double seconds)
{
    std::vector<float> velocities;
    player.setNoteCallback([&](int, uint8_t, float velocity) {
        if (velocity > 0.0f)
            velocities.push_back(velocity);
    });
    for (int i = 0; i < static_cast<int>(seconds * 48000 / 64); ++i)
        player.tick(64);

    return velocities;
}

constexpr const char* rock =
    "[0, 0.1, 36, 0.8], [0, 0.1, 42, 0.6], [0.5, 0.1, 42, 0.4], [1, 0.1, 38, 0.8], [1, 0.1, 42, 0.6],"
    "[1.5, 0.1, 42, 0.4], [1.75, 0.1, 38, 0.2], [2, 0.1, 36, 0.8], [2, 0.1, 42, 0.6], [2.5, 0.1, 36, 0.7],"
    "[2.5, 0.1, 42, 0.4], [3, 0.1, 38, 0.8], [3, 0.1, 42, 0.6], [3.5, 0.1, 42, 0.4]";

}

TEST_CASE("[Variations] The bundled beats are as written with the sliders in the middle")
{
    const auto isSame = [](const Sequence& written, const VariedSequence& varied) {
        const auto notes = varied.variation({});
        return notes.bars == written.bars && std::equal(notes.begin(), notes.end(), written.begin(), written.end(),
            [](const Note& lhs, const Note& rhs) {
                return lhs.timestamp == rhs.timestamp && lhs.duration == rhs.duration
                    && lhs.number == rhs.number && lhs.velocity == rhs.velocity;
            });
    };
    for (const auto& beat : loadBundledBeats()) {
        INFO(beat.written.name);
        REQUIRE( beat.parts.size() == beat.written.parts.size() );
        CHECK( beat.intro.has_value() == beat.written.intro.has_value() );
        CHECK( beat.ending.has_value() == beat.written.ending.has_value() );
        CHECK( (!beat.intro || isSame(*beat.written.intro, *beat.intro)) );
        CHECK( (!beat.ending || isSame(*beat.written.ending, *beat.ending)) );
        for (size_t i = 0; i < beat.parts.size(); ++i) {
            const auto& written = beat.written.parts[i];
            const auto& part = beat.parts[i];
            CHECK( isSame(written.mainLoop, part.loop) );
            CHECK( std::equal(written.fills.begin(), written.fills.end(), part.fills.begin(), part.fills.end(), isSame) );
            CHECK( (!part.transition || isSame(*written.transition, *part.transition)) );
        }
    }
}

TEST_CASE("[Variations] Each step of the busyness adds hits, within the length of the loop")
{
    for (const auto& beat : loadBundledBeats()) {
        for (size_t i = 0; i < beat.parts.size(); ++i) {
            const auto& loop = beat.parts[i].loop;
            const auto& written = beat.written.parts[i];
            INFO(beat.written.name << ", " << written.name);
            CHECK( countHits(loop, 0.0f) == static_cast<int>(written.mainLoop.size()) );
            CHECK( countHits(loop, -1.0f) > 0 );
            CHECK( countHits(loop, -1.0f) < countHits(loop, -0.5f) );
            CHECK( countHits(loop, 0.0f) < countHits(loop, 0.5f) );
            CHECK( countHits(loop, 0.5f) < countHits(loop, 1.0f) );
            CHECK( barCount(loop, beat.written.quartersPerBar) == barCount(written.mainLoop, beat.written.quartersPerBar) );
            CHECK( std::is_sorted(loop.begin(), loop.end(),
                [](const Note& lhs, const Note& rhs) { return lhs.timestamp < rhs.timestamp; }) );
        }
    }
}

TEST_CASE("[Variations] The busyness has many small steps")
{
    for (const auto& beat : loadBundledBeats()) {
        for (size_t i = 0; i < beat.parts.size(); ++i) {
            const auto& loop = beat.parts[i].loop;
            const auto& written = beat.written.parts[i];
            INFO(beat.written.name << ", " << written.name);
            const auto bars = barCount(written.mainLoop, beat.written.quartersPerBar);
            int previous = countHits(loop, -1.0f);
            int steps { 0 };
            for (int i = -99; i <= 100; ++i) {
                const int count = countHits(loop, static_cast<float>(i) / 100.0f);
                CHECK( count - previous <= bars );
                steps += count > previous ? 1 : 0;
                previous = count;
            }
            CHECK( steps >= 10 );
        }
    }
}

TEST_CASE("[Variations] The pulse and the backbeat are left at the lowest busyness")
{
    const auto beat = loadBeat(rock);
    const auto& loop = beat.parts[0].loop;
    CHECK( countHits(loop, -1.0f, 36) == 2 );
    CHECK( countHits(loop, -1.0f, 38) == 2 );
    CHECK( countHits(loop, -1.0f, 42) == 4 );
    // The ghost note goes first
    CHECK( countHits(loop, -0.1f, 38) == 2 );
    CHECK( countHits(loop, -0.1f, 42) == 8 );
}

TEST_CASE("[Variations] The pulse can be a train beat or a kick on all the beats")
{
    std::string train;
    std::string disco;
    for (int beat = 0; beat < 4; ++beat) {
        const auto time = std::to_string(beat);
        const std::string comma = beat > 0 ? "," : "";
        train += comma + "[" + time + ", 0.1, 38, 0.2], [" + time + ".5, 0.1, 38, 0.8]";
        disco += comma + "[" + time + ", 0.1, 36, 0.8], [" + time + ".5, 0.1, 46, 0.6]";
    }
    CHECK( countHits(loadBeat(train).parts[0].loop, -1.0f, 38) == 4 );
    CHECK( countHits(loadBeat(disco).parts[0].loop, -1.0f) == 8 );
}

TEST_CASE("[Variations] Something is left of a beat without a pulse")
{
    const auto beat = loadBeat("[0.25, 0.1, 62, 0.4], [0.75, 0.1, 63, 0.5], [1.25, 0.1, 62, 0.6], [1.75, 0.1, 63, 0.7],"
        "[2.25, 0.1, 62, 0.4], [2.75, 0.1, 63, 0.5], [3.25, 0.1, 62, 0.6], [3.75, 0.1, 63, 0.7]");
    CHECK( countHits(beat.parts[0].loop, -1.0f) >= 4 );
}

TEST_CASE("[Variations] The added hits follow the swing of the beat")
{
    // A light swing, between eighth notes and triplets
    std::string shuffle = "[0, 0.1, 36, 0.8], [1, 0.1, 38, 0.8], [2, 0.1, 36, 0.8], [3, 0.1, 38, 0.8]";
    for (int beat = 0; beat < 4; ++beat) {
        shuffle += ", [" + std::to_string(beat) + ", 0.1, 42, 0.6]";
        shuffle += ", [" + std::to_string(beat) + ".62, 0.1, 42, 0.5]";
    }
    const auto beat = loadBeat(shuffle);
    int kicks { 0 };
    for (const auto& note : beat.parts[0].loop) {
        if (note.busyness <= 0.0f || note.number != 36)
            continue;

        ++kicks;
        CHECK( std::abs(note.timestamp - std::floor(note.timestamp) - 0.62) < 0.02 );
    }
    CHECK( kicks > 0 );
}

TEST_CASE("[Variations] Odd and compound signatures keep their length")
{
    for (const std::string signature : { "[7, 8]", "[6, 8]", "[12, 8]", "[5, 4]", "[3, 4]", "[1, 16]" }) {
        INFO(signature);
        const auto beat = loadBeat("[0, 0.1, 36, 0.8], [0, 0.1, 42, 0.6], [0.1, 0.1, 38, 0.8], [0.2, 0.1, 42, 0.6]",
            "\"signature\": " + signature + ", ");
        const auto& loop = beat.parts[0].loop;
        const auto& written = beat.written.parts[0];
        CHECK( barCount(loop, beat.written.quartersPerBar) == barCount(written.mainLoop, beat.written.quartersPerBar) );
        CHECK( countHits(loop, 0.0f) == 4 );
    }
}

TEST_CASE("[Variations] The knobs act while the beat plays")
{
    const auto beat = loadBeat(rock);
    Player player;
    REQUIRE( player.loadBeat(beat) );
    player.setTempo(120.0); // Two seconds per bar
    player.start();
    play(player, 0.01); // Away from the bar line
    CHECK( play(player, 2.0).size() == 14 );
    player.setBusyness(-1.0f);
    CHECK( play(player, 2.0).size() == 8 );
    player.setBusyness(1.0f);
    CHECK( play(player, 2.0).size() > 14 );
    player.setBusyness(0.0f);

    const auto written = play(player, 2.0);
    player.setIntensity(-1.0f);
    const auto soft = play(player, 2.0);
    player.setIntensity(1.0f);
    const auto hard = play(player, 2.0);
    REQUIRE( written.size() == 14 );
    REQUIRE( soft.size() == 14 );
    REQUIRE( hard.size() == 14 );
    for (size_t i = 0; i < written.size(); ++i) {
        CHECK( soft[i] > 0.0f );
        CHECK( soft[i] < written[i] );
        CHECK( hard[i] > written[i] );
        CHECK( hard[i] <= 1.0f );
    }
}

namespace {

struct Hit {
    double time; // In quarters, from the start of the loop
    uint8_t number;
    float velocity;
};

/// The hits of each pass of a one-bar loop, from the second one on
std::vector<std::vector<Hit>> playBars(const VariedBeat& beat, float tightness, float intensity, int bars)
{
    Player player;
    REQUIRE( player.loadBeat(beat) );
    player.setTempo(120.0); // 24000 samples per quarter
    player.setTightness(tightness);
    player.setIntensity(intensity);
    std::vector<std::vector<Hit>> passes(static_cast<size_t>(bars));
    int now { 0 };
    player.setNoteCallback([&](int delay, uint8_t number, float velocity) {
        const double time = (now + delay) / 24000.0;
        // Early hits belong to the bar that comes
        const auto bar = static_cast<size_t>((time + 0.1) / 4.0);
        if (velocity > 0.0f && bar >= 1 && bar <= passes.size())
            passes[bar - 1].push_back({ time - bar * 4.0, number, velocity });
    });
    player.start();
    for (; now < (bars + 2) * 4 * 24000; now += 64)
        player.tick(64);

    for (auto& pass : passes) {
        std::sort(pass.begin(), pass.end(), [](const Hit& lhs, const Hit& rhs) {
            return std::lround(lhs.time * 4.0) != std::lround(rhs.time * 4.0)
                ? lhs.time < rhs.time : lhs.number < rhs.number;
        });
    }
    return passes;
}

// Played by hand: some hits are off by up to 0.03 quarters
constexpr const char* played =
    "[0, 0.1, 36, 0.8], [0, 0.1, 42, 0.62], [0.52, 0.1, 42, 0.42], [1.01, 0.1, 38, 0.82], [0.99, 0.1, 42, 0.55],"
    "[1.48, 0.1, 42, 0.36], [1.77, 0.1, 38, 0.2], [2.01, 0.1, 36, 0.76], [2.02, 0.1, 42, 0.66], [2.53, 0.1, 42, 0.45],"
    "[3, 0.1, 38, 0.78], [2.99, 0.1, 42, 0.58], [3.47, 0.1, 42, 0.38]";

}

TEST_CASE("[Variations] High intensity leans on the accents")
{
    const auto beat = loadBeat(rock);
    const auto written = playBars(beat, 0.0f, 0.0f, 1)[0];
    const auto hard = playBars(beat, 0.0f, 1.0f, 1)[0];
    REQUIRE( hard.size() == written.size() );
    float backbeat { 0.0f };
    float offbeatHat { 0.0f };
    float ghost { 0.0f };
    for (size_t i = 0; i < hard.size(); ++i) {
        const float change = hard[i].velocity - written[i].velocity;
        if (hard[i].number == 38)
            (written[i].velocity < 0.3f ? ghost : backbeat) = change;
        else if (hard[i].number == 42 && written[i].velocity < 0.5f)
            offbeatHat = change;
    }
    CHECK( backbeat > 0.1f );
    CHECK( offbeatHat < 0.75f * backbeat );
    CHECK( ghost < 0.5f * backbeat );
}

TEST_CASE("[Variations] A tight beat is on the grid, and the same in each bar")
{
    const auto beat = loadBeat(played);
    const auto spreadOf = [](const std::vector<Hit>& hits) {
        double worst { 0.0 };
        float softest { 1.0f };
        float loudest { 0.0f };
        for (const auto& hit : hits) {
            // The offbeats, whatever their common delay
            if (hit.number != 42 || std::lround(hit.time * 2.0) % 2 == 0)
                continue;

            worst = std::max(worst, std::abs(hit.time - std::round(hit.time * 2.0) / 2.0));
            softest = std::min(softest, hit.velocity);
            loudest = std::max(loudest, hit.velocity);
        }
        return std::pair { worst, loudest - softest };
    };
    const auto written = playBars(beat, 0.0f, 0.0f, 2);
    const auto tight = playBars(beat, 1.0f, 0.0f, 2);
    REQUIRE( tight[0].size() == 13 );
    REQUIRE( tight[1].size() == 13 );
    CHECK( spreadOf(written[0]).first > 0.025 );
    CHECK( spreadOf(tight[0]).first < 0.01 );
    CHECK( spreadOf(tight[0]).second < 0.3f * spreadOf(written[0]).second );
    for (size_t i = 0; i < tight[0].size(); ++i) {
        CHECK( std::abs(tight[0][i].time - tight[1][i].time) < 1e-3 );
        CHECK( tight[0][i].velocity == tight[1][i].velocity );
    }
}

TEST_CASE("[Variations] A loose beat changes in each bar around hits that stay in place")
{
    const auto beat = loadBeat(rock);
    constexpr int bars { 32 };
    const auto loose = playBars(beat, -1.0f, 0.0f, bars);
    double anchors { 0.0 };
    double hats { 0.0 };
    double hatMean { 0.0 };
    for (const auto& pass : loose) {
        REQUIRE( pass.size() == 14 );
        for (const auto& hit : pass) {
            const double offset = (hit.time - std::round(hit.time * 4.0) / 4.0) * 0.5; // In seconds
            if (hit.number == 42 && std::lround(hit.time * 2.0) % 2 == 1) {
                hats = std::max(hats, std::abs(offset));
                hatMean += offset / (4 * bars);
            } else if (hit.velocity > 0.6f && hit.number != 42 && std::lround(hit.time * 4.0) % 4 == 0) {
                anchors = std::max(anchors, std::abs(offset));
            }
        }
    }
    CHECK( anchors < 0.013 );
    CHECK( hats > 0.02 );
    CHECK( hats < 0.039 );
    CHECK( std::abs(hatMean) < 0.004 ); // Neither late nor early as a whole
    CHECK( loose[0][1].velocity != loose[1][1].velocity );
}

TEST_CASE("[Variations] No hit is lost or doubled when the beats are loose or tight")
{
    for (const auto& beat : loadBundledBeats()) {
        INFO(beat.written.name);
        PerformanceOptions options;
        const auto count = perform(beat.written, options).notes.size();
        for (const float tightness : { -1.0f, -0.3f, 0.5f, 1.0f }) {
            options.tightness = tightness;
            INFO(tightness);
            // Two hits of a drum a few milliseconds apart around a change can merge or not
            const auto difference = static_cast<int>(perform(beat.written, options).notes.size()) - static_cast<int>(count);
            CHECK( std::abs(difference) <= 8 );
        }
    }
}

TEST_CASE("[Variations] A fill asked for right before a hit that could come early replaces it")
{
    std::error_code error;
    const auto written = BeatDescription::buildFromString("test.json", R"({ "name": "Test", "bpm": 120, "parts": [ {
        "sequence": { "notes": [[0, 0.1, 36, 0.8], [1, 0.1, 42, 0.6], [1.5, 0.1, 42, 0.6], [2, 0.1, 42, 0.6], [3, 0.1, 42, 0.6]] },
        "fills": [ { "bars": 1, "notes": [[0, 0.1, 45, 0.8], [1.5, 0.1, 45, 0.8], [2, 0.1, 45, 0.8], [3, 0.1, 45, 0.8]] } ] } ] })", error);
    REQUIRE( written );
    const VariedBeat beat { *written };
    Player player;
    REQUIRE( player.loadBeat(beat) );
    std::vector<int> numbers;
    player.setNoteCallback([&](int, uint8_t number, float velocity) {
        if (velocity > 0.0f)
            numbers.push_back(number);
    });
    player.start();
    const auto advance = [&](double quarters) {
        for (int i = 0; i < static_cast<int>(quarters * 24000 / 16); ++i)
            player.tick(16);
    };
    advance(1.49);
    CHECK( numbers == std::vector<int> { 36, 42 } );
    player.fillIn();
    advance(1.0);
    CHECK( numbers == std::vector<int> { 36, 42, 45, 45 } );
}

TEST_CASE("[Variations] No hit is lost or doubled when the sliders move during the loop")
{
    const auto beat = loadBeat(played);
    std::mt19937 random { 1 };
    const auto position = [&] { return static_cast<float>(random() % 201) / 100.0f - 1.0f; };
    Player player;
    REQUIRE( player.loadBeat(beat) );
    std::map<int, int> counts;
    player.setNoteCallback([&](int, uint8_t number, float velocity) { counts[number] += velocity > 0.0f ? 1 : 0; });
    player.start();
    // 100 bars and a bit: the first hit of the last one is there
    constexpr int bars { 100 };
    const double samplesPerQuarter = 48000.0 * 60.0 / 100.0;
    for (int now = 0; now < bars * 4 * samplesPerQuarter + 4800; now += 64) {
        player.setTightness(position());
        player.setIntensity(position());
        player.tick(64);
    }
    CHECK( counts[36] == 2 * bars + 1 );
    CHECK( counts[38] == 3 * bars );
    CHECK( counts[42] == 8 * bars + 1 );
}

TEST_CASE("[Variations] The hits that could be added do not change how the written ones tighten")
{
    const auto beat = loadBeat(rock);
    const auto meanHat = [&](float tightness) {
        float sum { 0.0f };
        for (const auto& note : beat.parts[0].loop.variation({ 0.0f, 0.0f, tightness }))
            sum += note.number == 42 ? note.velocity : 0.0f;
        return sum / 8.0f;
    };
    CHECK( std::abs(meanHat(0.0f) - 0.5f) < 1e-3f );
    CHECK( std::abs(meanHat(1.0f) - 0.5f) < 1e-3f );
}

TEST_CASE("[Variations] The sixteenth notes of a 12/8 are neither on the beats nor on its grid")
{
    // The third hat of each beat is a bit late
    std::string notes = "[0, 0.1, 36, 0.8], [1.5, 0.1, 38, 0.8], [3, 0.1, 36, 0.8], [4.5, 0.1, 38, 0.8]";
    for (int eighth = 0; eighth < 12; ++eighth)
        notes += ", [" + std::to_string(eighth * 0.5 + (eighth == 5 ? 0.03 : 0.0)) + ", 0.1, 42, 0.6]";

    std::error_code error;
    const auto written = BeatDescription::buildFromString("test.json",
        R"({ "name": "Test", "bpm": 60, "signature": [12, 8], "parts": [ { "sequence": { "notes": [)" + notes + "] } } ] }", error);
    REQUIRE( written );
    const VariedBeat beat { *written };
    int sixteenths { 0 };
    for (const auto& note : beat.parts[0].loop) {
        if (note.number != 42)
            continue;

        if (note.busyness > 0.0f) {
            ++sixteenths;
            CHECK( note.accent < 0.2f );
        } else if (std::abs(note.timestamp - 2.53) < 1e-6) {
            CHECK( note.variation({ 0.0f, 0.0f, 1.0f }).timestamp < 2.51 );
        }
    }
    CHECK( sixteenths == 12 );
}

TEST_CASE("[Variations] A 6/8 gets its eighth notes before the sixteenths")
{
    std::error_code error;
    const auto written = BeatDescription::buildFromString("test.json", R"({ "name": "Test", "bpm": 60, "signature": [6, 8], "parts": [ {
        "sequence": { "notes": [[0, 0.1, 36, 0.8], [0, 0.1, 42, 0.6], [1.5, 0.1, 38, 0.8], [1.5, 0.1, 42, 0.6]] } } ] })", error);
    REQUIRE( written );
    const VariedBeat beat { *written };
    for (const auto& note : beat.parts[0].loop) {
        INFO(note.timestamp);
        CHECK( std::abs(note.timestamp * 2.0 - std::round(note.timestamp * 2.0)) < 0.1 );
    }
}

TEST_CASE("[Variations] A late first beat can be tightened, and never comes before the bar line")
{
    const auto beat = loadBeat("[0, 0.1, 36, 0.8], [0, 0.1, 42, 0.6], [2, 0.1, 42, 0.6], [4.03, 0.1, 36, 0.8], [6, 0.1, 42, 0.6], [6, 0.1, 36, 0.8]");
    const auto& loop = beat.parts[0].loop;
    const auto kick = std::find_if(loop.begin(), loop.end(),
        [](const VariedNote& note) { return note.number == 36 && std::abs(note.timestamp - 4.03) < 1e-6; });
    REQUIRE( kick != loop.end() );
    CHECK( kick->variation({ 0.0f, 0.0f, 1.0f }).timestamp < 4.02 );
    bool isEarlier { false };
    for (unsigned pass = 0; pass < 200; ++pass) {
        const double time = kick->variation({ 0.0f, 0.0f, -1.0f }, pass).timestamp;
        CHECK( time >= 4.0 );
        isEarlier = isEarlier || time < 4.03;
        for (const auto& note : loop.variation({ 0.0f, 0.0f, -1.0f }, pass))
            CHECK( note.timestamp >= 0.0 );
    }
    CHECK( isEarlier );
}

TEST_CASE("[Variations] No setting makes a velocity go over 1")
{
    const auto beat = loadBeat("[0, 0.1, 36, 1], [1, 0.1, 42, 0.98], [1.5, 0.1, 42, 1], [2.75, 0.1, 42, 1]");
    for (const float intensity : { -0.01f, 0.0f, 1.0f }) {
        for (unsigned pass = 0; pass < 50; ++pass) {
            for (const auto& note : beat.parts[0].loop.variation({ 1.0f, intensity, -1.0f }, pass))
                CHECK( note.velocity <= 1.0f );
        }
    }
}

TEST_CASE("[Variations] Two close hits of a drum both play when a loose beat swaps them")
{
    const auto beat = loadBeat("[0, 0.05, 36, 0.8], [1.53, 0.05, 42, 0.6], [1.56, 0.05, 42, 0.6]");
    const Settings loose { 0.0f, 0.0f, -1.0f };
    Player player;
    REQUIRE( player.loadBeat(beat) );
    player.setTightness(-1.0f);
    int hats { 0 };
    player.setNoteCallback([&](int, uint8_t number, float velocity) { hats += number == 42 && velocity > 0.0f; });
    player.start();
    constexpr unsigned bars { 200 };
    for (int now = 0; now < static_cast<int>(bars * 4 * 48000 * 60 / 100); now += 64)
        player.tick(64);

    // Only the ones that sound as one are merged
    int expected { 0 };
    int swapped { 0 };
    for (unsigned pass = 0; pass < bars; ++pass) {
        const auto& loop = beat.parts[0].loop;
        const auto first = std::find_if(loop.begin(), loop.end(), [](const VariedNote& note) { return note.timestamp == 1.53; });
        const auto second = std::find_if(loop.begin(), loop.end(), [](const VariedNote& note) { return note.timestamp == 1.56; });
        const double distance = second->variation(loose, pass).timestamp - first->variation(loose, pass).timestamp;
        expected += std::abs(distance) > 0.015 ? 2 : 1;
        swapped += distance < -0.015;
    }
    CHECK( swapped > 0 );
    CHECK( std::abs(hats - expected) <= 1 );
}

TEST_CASE("[Variations] The busyness adds ghost notes on the snare, not on a hand clap")
{
    const std::string kicks = "[0, 0.1, 36, 0.8], [2, 0.1, 36, 0.8], ";
    const auto clapOnly = loadBeat(kicks + "[1, 0.1, 39, 0.8], [3, 0.1, 39, 0.8]");
    CHECK( countHits(clapOnly.parts[0].loop, 1.0f, 39) == 2 );
    CHECK( countHits(clapOnly.parts[0].loop, 1.0f, 37) == 0 );
    const auto both = loadBeat(kicks + "[1, 0.1, 39, 0.8], [1, 0.1, 38, 0.8], [3, 0.1, 39, 0.8], [3, 0.1, 38, 0.8]");
    CHECK( countHits(both.parts[0].loop, 1.0f, 39) == 2 );
    CHECK( countHits(both.parts[0].loop, 1.0f, 38) > 2 );
}

TEST_CASE("[Variations] The busyness does not add kicks faster than a foot")
{
    const std::string notes = "[0, 0.1, 36, 0.8], [1, 0.1, 42, 0.6], [2, 0.1, 42, 0.6], [3, 0.1, 42, 0.6]";
    std::error_code error;
    const auto written = BeatDescription::buildFromString("test.json",
        R"({ "name": "Test", "bpm": 160, "parts": [ { "sequence": { "notes": [)" + notes + "] } } ] }", error);
    REQUIRE( written );
    const VariedBeat beat { *written };
    double previous { -1.0 };
    for (const auto& note : beat.parts[0].loop.variation({ 1.0f })) {
        if (note.number != 36)
            continue;

        CHECK( note.timestamp - previous > 0.4 );
        previous = note.timestamp;
    }
}

TEST_CASE("[Variations] The hits that are added depend on the tempo that plays")
{
    // Eighth notes on the hats: the sixteenths in between need 0.125 s each, as at 120 bpm
    const auto beat = loadBeat(rock);
    const auto& loop = beat.parts[0].loop;
    const auto countAt = [&](double speed, float busyness) { return loop.variation({ busyness, 0.0f, 0.0f, speed }).size(); };
    CHECK( countAt(1.2, 1.0f) == countAt(1.0, 1.0f) );
    CHECK( countAt(1.21, 1.0f) < countAt(1.0, 1.0f) );
    CHECK( countAt(3.0, 1.0f) < countAt(1.21, 1.0f) );
    // The written ones always play
    CHECK( countAt(3.0, 0.0f) == 14 );
    CHECK( countAt(0.3, 0.0f) == 14 );

    // Written too fast for the sixteenths, which come when it is played slower
    std::error_code error;
    const auto written = BeatDescription::buildFromString("test.json",
        R"({ "name": "Test", "bpm": 200, "parts": [ { "sequence": { "notes": [)" + std::string(rock) + "] } } ] }", error);
    REQUIRE( written );
    const VariedBeat fast { *written };
    const auto hatsAt = [&](double speed, float busyness) {
        const auto notes = fast.parts[0].loop.variation({ busyness, 0.0f, 0.0f, speed });
        return std::count_if(notes.begin(), notes.end(), [](const Note& note) { return note.number == 42; });
    };
    CHECK( hatsAt(1.0, 1.0f) == 8 );
    CHECK( hatsAt(0.5, 1.0f) == 16 );
    // A few at a time
    CHECK( hatsAt(0.5, 0.5f) > 8 );
    CHECK( hatsAt(0.5, 0.5f) < 16 );
}

TEST_CASE("[Variations] The player leaves out the hits that are too fast for its tempo")
{
    const auto beat = loadBeat(rock);
    Player player;
    REQUIRE( player.loadBeat(beat) );
    player.setBusyness(1.0f);
    player.start();
    const auto countAt = [&](double bpm) {
        player.setTempo(bpm);
        return play(player, 8 * 4 * 60.0 / bpm).size() / 8.0;
    };
    const auto expectedAt = [&](double bpm) {
        return static_cast<double>(beat.parts[0].loop.variation({ 1.0f, 0.0f, 0.0f, bpm / 100.0 }).size());
    };
    CHECK( std::abs(countAt(100.0) - expectedAt(100.0)) < 0.5 );
    CHECK( std::abs(countAt(240.0) - expectedAt(240.0)) < 0.5 );
    CHECK( expectedAt(240.0) < expectedAt(100.0) );
}

TEST_CASE("[Variations] A low busyness keeps the eighth notes and the accents of the fills")
{
    std::error_code error;
    // Sixteenth notes on the snare, with an accent on one of them, up to a crash
    std::string notes;
    for (int i = 0; i < 16; ++i)
        notes += "[" + std::to_string(i * 0.25) + ", 0.1, 38, " + (i == 7 ? "0.95" : "0.7") + "], ";

    const std::string sequence = R"({ "notes": [[0, 0.1, 36, 0.8], [2, 0.1, 36, 0.8]] })";
    const auto written = BeatDescription::buildFromString("test.json", R"({ "name": "Test", "bpm": 100, "parts": [ {
        "sequence": )" + sequence + R"(, "fills": [ { "notes": [)" + notes + "[4, 0.1, 49, 0.9]] } ] } ] }", error);
    REQUIRE( written );
    const VariedBeat beat { *written };
    const auto timesAt = [&](float busyness) {
        std::vector<double> times;
        for (const auto& note : beat.parts[0].fills[0].variation({ busyness }))
            times.push_back(note.timestamp);
        return times;
    };
    CHECK( timesAt(-1.0f) == std::vector<double> { 0.0, 0.5, 1.0, 1.5, 1.75, 2.0, 2.5, 3.0, 3.5, 4.0 } );
    CHECK( timesAt(-0.5f).size() > 10 );
    CHECK( timesAt(-0.5f).size() < 17 );
    CHECK( timesAt(0.0f).size() == 17 );
    CHECK( timesAt(1.0f).size() == 17 );
}

TEST_CASE("[Variations] A low busyness keeps the eighth notes of the fills in 6/8 and 12/8")
{
    for (const int eighths : { 6, 12 }) {
        INFO(eighths);
        std::string notes, doubled;
        for (int i = 0; i < 2 * eighths; ++i) {
            const auto note = "[" + std::to_string(i * 0.25) + ", 0.1, 38, 0.7]";
            notes += i % 2 == 0 ? (i > 0 ? ", " : "") + note : "";
            doubled += (i > 0 ? ", " : "") + note;
        }
        std::error_code error;
        const auto written = BeatDescription::buildFromString("test.json", R"({ "name": "Test", "bpm": 80, "signature": [)"
            + std::to_string(eighths) + R"(, 8], "parts": [ { "sequence": { "notes": [[0, 0.1, 36, 0.8], [1.5, 0.1, 38, 0.8]] },
            "fills": [ { "bars": 1, "notes": [)" + notes + R"(] }, { "bars": 1, "notes": [)" + doubled + "] } ] } ] }", error);
        REQUIRE( written );
        const VariedBeat beat { *written };
        const auto& fills = beat.parts[0].fills;
        CHECK( fills[0].variation({ -1.0f }).size() == static_cast<size_t>(eighths) );
        // The sixteenth notes leave, except for the last hit
        CHECK( fills[1].variation({ -1.0f }).size() == static_cast<size_t>(eighths + 1) );
    }
}

TEST_CASE("[Variations] The bundled fills keep their ends and no big hole at a low busyness")
{
    for (const auto& beat : loadBundledBeats()) {
        for (const auto& part : beat.parts) {
            for (const auto& fill : part.fills) {
                INFO(beat.written.name);
                const auto notes = fill.variation({ -1.0f });
                REQUIRE( !notes.empty() );
                CHECK( notes.front().timestamp == fill.front().timestamp );
                CHECK( notes.back().timestamp == fill.back().timestamp );
                const auto longestGap = [](const auto& sequence) {
                    double gap { 0.0 };
                    for (size_t i = 1; i < sequence.size(); ++i)
                        gap = std::max(gap, sequence[i].timestamp - sequence[i - 1].timestamp);
                    return gap;
                };
                CHECK( longestGap(notes) < std::max(longestGap(fill), 0.5) + 0.55 );
            }
        }
    }
}

TEST_CASE("[Variations] The accents that the host plays follow the intensity")
{
    auto* player = batteur_new();
    CHECK( batteur_get_accent_velocity(player, 0.8f) == 0.8f );
    batteur_set_intensity(player, -1.0f);
    CHECK( batteur_get_accent_velocity(player, 0.8f) < 0.6f );
    CHECK( batteur_get_accent_velocity(player, 0.8f) > 0.2f );
    batteur_set_intensity(player, 1.0f);
    CHECK( batteur_get_accent_velocity(player, 0.8f) > 0.8f );
    CHECK( batteur_get_accent_velocity(player, 0.8f) <= 1.0f );
    batteur_free(player);
    CHECK( batteur_get_accent_velocity(nullptr, 0.8f) == 0.8f );
}

TEST_CASE("[Variations] The knobs stay within their range")
{
    auto* player = batteur_new();
    CHECK( batteur_get_busyness(player) == 0.0f );
    CHECK( batteur_get_intensity(player) == 0.0f );
    CHECK( batteur_get_tightness(player) == 0.0f );
    batteur_set_tightness(player, 7.0f);
    CHECK( batteur_get_tightness(player) == 1.0f );
    batteur_set_busyness(player, 3.0f);
    batteur_set_intensity(player, -3.0f);
    CHECK( batteur_get_busyness(player) == 1.0f );
    CHECK( batteur_get_intensity(player) == -1.0f );
    batteur_set_busyness(player, std::numeric_limits<float>::quiet_NaN());
    CHECK( batteur_get_busyness(player) == 0.0f );
    batteur_free(player);
    batteur_set_busyness(nullptr, 1.0f);
    CHECK( batteur_get_busyness(nullptr) == 0.0f );
}

TEST_CASE("[Variations] The hits of the loops can be listed")
{
    auto beat = loadBeat(rock);
    auto* handle = batteur_load_beat_from_string("test.json", beatFile(rock).c_str());
    REQUIRE( handle );
    const auto& loop = beat.parts.front().loop;
    REQUIRE( batteur_get_total_loop_notes(handle, 0) == static_cast<int>(loop.size()) );
    int written { 0 };
    for (int i = 0; i < batteur_get_total_loop_notes(handle, 0); ++i) {
        batteur_loop_note_t note {};
        REQUIRE( batteur_get_loop_note(handle, 0, i, &note) );
        CHECK( note.position == loop[static_cast<size_t>(i)].timestamp );
        written += note.busyness <= 0.0f;
        CHECK( std::isinf(note.fastest_tempo) == (note.busyness <= 0.0f || std::isinf(loop[static_cast<size_t>(i)].fastestSpeed)) );
    }
    CHECK( written == static_cast<int>(beat.written.parts.front().mainLoop.size()) );

    batteur_loop_note_t note {};
    CHECK_FALSE( batteur_get_loop_note(handle, 0, -1, &note) );
    CHECK_FALSE( batteur_get_loop_note(handle, 0, static_cast<int>(loop.size()), &note) );
    CHECK_FALSE( batteur_get_loop_note(handle, 0, 0, nullptr) );
    CHECK( batteur_get_total_loop_notes(handle, 1) == 0 );
    CHECK( batteur_get_total_loop_notes(nullptr, 0) == 0 );
    batteur_free_beat(handle);
}

TEST_CASE("[Variations] A loop tells how long it lasts, with or without an explicit length")
{
    const auto barsOf = [](const std::string& sequence) {
        const auto file = R"({ "name": "Test", "bpm": 100, "parts": [ { "sequence": )" + sequence + " } ] }";
        auto* beat = batteur_load_beat_from_string("test.json", file.c_str());
        REQUIRE( beat );
        const int bars = batteur_get_loop_bars(beat, 0);
        CHECK( batteur_get_loop_bars(beat, 1) == 0 );
        batteur_free_beat(beat);
        return bars;
    };
    CHECK( barsOf(R"({ "notes": [[0, 0.1, 36, 0.8]] })") == 1 );
    CHECK( barsOf(R"({ "notes": [[0, 0.1, 36, 0.8], [5, 0.1, 38, 0.8]] })") == 2 );
    CHECK( barsOf(R"({ "notes": [[0, 0.1, 36, 0.8], [4, 0.1, 36, 0.8]] })") == 1 );
    CHECK( barsOf(R"({ "bars": 4, "notes": [[0, 0.1, 36, 0.8], [5, 0.1, 38, 0.8]] })") == 4 );
    CHECK( batteur_get_loop_bars(nullptr, 0) == 0 );
}
