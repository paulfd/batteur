// The busyness and the intensity of the player
#include "BeatDescription.h"
#include "Performer.h"
#include "Player.h"
#include "batteur.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace batteur;
using batteur_render::PerformanceOptions;
using batteur_render::PerformedNote;
using batteur_render::perform;

namespace {

std::vector<std::unique_ptr<BeatDescription>> loadBundledBeats()
{
    std::vector<std::unique_ptr<BeatDescription>> beats;
    for (const auto& entry : fs::directory_iterator("beats")) {
        if (entry.path().extension() != ".json")
            continue;

        std::error_code error;
        beats.push_back(BeatDescription::buildFromFile(entry.path(), error));
        REQUIRE( beats.back() );
    }
    return beats;
}

std::unique_ptr<BeatDescription> loadBeat(const std::string& notes, const std::string& more = {})
{
    std::error_code error;
    auto beat = BeatDescription::buildFromString("test.json",
        R"({ "name": "Test", "bpm": 100, )" + more + R"("parts": [ { "sequence": { "notes": [)" + notes + "] } } ] }", error);
    REQUIRE( beat );
    return beat;
}

int countHits(const Sequence& loop, float busyness, int number = -1)
{
    return static_cast<int>(std::count_if(loop.begin(), loop.end(), [=](const Note& note) {
        return note.busyness <= busyness && (number < 0 || note.number == number);
    }));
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

TEST_CASE("[Variations] The bundled beats play as written with the knobs in the middle")
{
    for (const auto& beat : loadBundledBeats()) {
        INFO(beat->name);
        const auto varied = perform(*beat, {});
        for (auto& part : beat->parts)
            part.variedLoop.clear();

        const auto written = perform(*beat, {});
        REQUIRE( varied.notes.size() == written.notes.size() );
        const bool same = std::equal(varied.notes.begin(), varied.notes.end(), written.notes.begin(),
            [](const PerformedNote& lhs, const PerformedNote& rhs) {
                return std::abs(lhs.time - rhs.time) <= 1 && lhs.number == rhs.number && lhs.velocity == rhs.velocity;
            });
        CHECK( same );
    }
}

TEST_CASE("[Variations] Each step of the busyness adds hits, within the length of the loop")
{
    for (const auto& beat : loadBundledBeats()) {
        for (const auto& part : beat->parts) {
            INFO(beat->name << ", " << part.name);
            const auto& loop = part.variedLoop;
            CHECK( countHits(loop, 0.0f) == static_cast<int>(part.mainLoop.size()) );
            CHECK( countHits(loop, -1.0f) > 0 );
            CHECK( countHits(loop, -1.0f) < countHits(loop, -0.5f) );
            CHECK( countHits(loop, 0.0f) < countHits(loop, 0.5f) );
            CHECK( countHits(loop, 0.5f) < countHits(loop, 1.0f) );
            CHECK( barCount(loop, beat->quartersPerBar) == barCount(part.mainLoop, beat->quartersPerBar) );
            CHECK( std::is_sorted(loop.begin(), loop.end(),
                [](const Note& lhs, const Note& rhs) { return lhs.timestamp < rhs.timestamp; }) );
        }
    }
}

TEST_CASE("[Variations] The busyness has many small steps")
{
    for (const auto& beat : loadBundledBeats()) {
        for (const auto& part : beat->parts) {
            INFO(beat->name << ", " << part.name);
            const auto bars = barCount(part.mainLoop, beat->quartersPerBar);
            int previous = countHits(part.variedLoop, -1.0f);
            int steps { 0 };
            for (int i = -99; i <= 100; ++i) {
                const int count = countHits(part.variedLoop, static_cast<float>(i) / 100.0f);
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
    const auto& loop = beat->parts[0].variedLoop;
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
    CHECK( countHits(loadBeat(train)->parts[0].variedLoop, -1.0f, 38) == 4 );
    CHECK( countHits(loadBeat(disco)->parts[0].variedLoop, -1.0f) == 8 );
}

TEST_CASE("[Variations] Something is left of a beat without a pulse")
{
    const auto beat = loadBeat("[0.25, 0.1, 62, 0.4], [0.75, 0.1, 63, 0.5], [1.25, 0.1, 62, 0.6], [1.75, 0.1, 63, 0.7],"
        "[2.25, 0.1, 62, 0.4], [2.75, 0.1, 63, 0.5], [3.25, 0.1, 62, 0.6], [3.75, 0.1, 63, 0.7]");
    CHECK( countHits(beat->parts[0].variedLoop, -1.0f) >= 4 );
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
    for (const auto& note : beat->parts[0].variedLoop) {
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
        const auto& part = beat->parts[0];
        CHECK( barCount(part.variedLoop, beat->quartersPerBar) == barCount(part.mainLoop, beat->quartersPerBar) );
        CHECK( countHits(part.variedLoop, 0.0f) == 4 );
    }
}

TEST_CASE("[Variations] The knobs act while the beat plays")
{
    const auto beat = loadBeat(rock);
    Player player;
    REQUIRE( player.loadBeatDescription(*beat) );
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

TEST_CASE("[Variations] The knobs stay within their range")
{
    auto* player = batteur_new();
    CHECK( batteur_get_busyness(player) == 0.0f );
    CHECK( batteur_get_intensity(player) == 0.0f );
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
