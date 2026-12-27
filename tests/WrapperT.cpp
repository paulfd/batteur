// Loading and inspecting beats, and null handles. See BehaviorT.cpp for how they
// are played.
#include "batteur.h"
#include "StyFixtures.h"
#include <filesystem>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <string>

using namespace Catch::literals;
namespace fs = std::filesystem;

namespace {

const char* testBeat = R"(
{
    "name": "Wrapper test",
    "bpm": 120.0,
    "quarters_per_bar": 4,
    "parts": [
        {
            "name": "First",
            "sequence": { "notes": [[0.0, 0.25, 36, 0.8]] },
            "fills": [
                { "notes": [[2.0, 0.25, 38, 0.8]] },
                { "notes": [[3.0, 0.25, 39, 0.8]] }
            ]
        },
        {
            "name": "Second",
            "sequence": { "notes": [[0.0, 0.25, 37, 0.8]] },
            "fills": [{ "notes": [[2.0, 0.25, 38, 0.8]] }]
        }
    ]
}
)";

void ignoreNote(int, uint8_t, float, void*) {}

}

TEST_CASE("[Wrapper] Null beats are handled gracefully")
{
    REQUIRE( batteur_get_beat_name(nullptr) == nullptr );
    REQUIRE( batteur_get_beat_author(nullptr) == nullptr );
    REQUIRE( batteur_get_beat_license(nullptr) == nullptr );
    REQUIRE( batteur_get_beat_source(nullptr) == nullptr );
    REQUIRE( batteur_get_beat_comment(nullptr) == nullptr );
    REQUIRE( batteur_get_part_name(nullptr, 0) == nullptr );
    REQUIRE( batteur_get_total_parts(nullptr) == 0 );
    REQUIRE( batteur_get_total_fills(nullptr, 0) == 0 );
    REQUIRE( batteur_get_time_numerator(nullptr) == 0 );
    REQUIRE( batteur_get_time_denominator(nullptr) == 0 );
    batteur_free_beat(nullptr);
}

TEST_CASE("[Wrapper] Null players are handled gracefully")
{
    REQUIRE( !batteur_load(nullptr, nullptr) );
    REQUIRE( !batteur_playing(nullptr) );
    REQUIRE( batteur_get_tempo(nullptr) == 120.0_a );
    REQUIRE( batteur_get_current_beat(nullptr) == nullptr );
    REQUIRE( batteur_get_status(nullptr) == BATTEUR_STOPPED );
    REQUIRE( batteur_get_bar_position(nullptr) == 0.0_a );
    REQUIRE( batteur_get_part_index(nullptr) == 0 );
    REQUIRE( batteur_get_fill_index(nullptr) == 0 );

    // None of the commands should dereference the null player
    batteur_set_sample_rate(nullptr, 44100.0);
    batteur_note_cb(nullptr, &ignoreNote, nullptr);
    batteur_set_tempo(nullptr, 100.0);
    batteur_tick(nullptr, 256);
    batteur_fill_in(nullptr);
    batteur_break(nullptr);
    batteur_next(nullptr);
    batteur_stop(nullptr);
    batteur_start(nullptr);
    batteur_start_without_intro(nullptr);
    batteur_all_off(nullptr);
    batteur_free(nullptr);
}

TEST_CASE("[Wrapper] Loading a beat from a file")
{
    const auto path = (fs::current_path() / "tests/files/shuffle.json").string();
    auto* beat = batteur_load_beat(path.c_str());
    REQUIRE( beat != nullptr );
    REQUIRE( std::string(batteur_get_beat_name(beat)) == "Slow shuffle" );
    REQUIRE( batteur_get_total_parts(beat) == 2 );
    batteur_free_beat(beat);
}

TEST_CASE("[Wrapper] Loading a Yamaha style file directly")
{
    const auto path = batteur_test::styleFixturePath("test_style.sty").string();
    auto* beat = batteur_load_beat(path.c_str());
    REQUIRE( beat != nullptr );
    REQUIRE( std::string(batteur_get_beat_name(beat)) == "Test Style" );
    REQUIRE( batteur_get_total_parts(beat) == 2 );
    REQUIRE( std::string(batteur_get_part_name(beat, 0)) == "Main A" );
    REQUIRE( batteur_get_total_fills(beat, 0) == 1 );
    REQUIRE( batteur_get_total_fills(beat, 1) == 0 );
    REQUIRE( batteur_get_time_numerator(beat) == 4 );
    REQUIRE( batteur_get_time_denominator(beat) == 4 );
    batteur_free_beat(beat);

    // A MIDI file without style sections is not a beat
    const auto midi = (fs::current_path() / "tests/files/test_file_1.mid").string();
    REQUIRE( batteur_load_beat(midi.c_str()) == nullptr );
    REQUIRE( batteur_load_beat(nullptr) == nullptr );
}

TEST_CASE("[Wrapper] Beat introspection")
{
    auto* beat = batteur_load_beat_from_string("virtual.json", testBeat);
    REQUIRE( beat != nullptr );

    REQUIRE( std::string(batteur_get_beat_name(beat)) == "Wrapper test" );
    REQUIRE( batteur_get_total_parts(beat) == 2 );
    REQUIRE( std::string(batteur_get_part_name(beat, 0)) == "First" );
    REQUIRE( std::string(batteur_get_part_name(beat, 1)) == "Second" );
    REQUIRE( batteur_get_total_fills(beat, 0) == 2 );
    REQUIRE( batteur_get_total_fills(beat, 1) == 1 );
    REQUIRE( batteur_get_time_numerator(beat) == 4 );
    REQUIRE( batteur_get_time_denominator(beat) == 4 );

    SECTION("Origin and license")
    {
        const char* licensed = R"({ "name": "Licensed", "author": "Jane Doe", "license": "CC-BY-4.0",
            "source": "https://example.com", "comment": "Shortened", "parts": [
            { "name": "Only", "sequence": { "notes": [[0.0, 0.25, 36, 0.5]] } } ] })";
        auto* other = batteur_load_beat_from_string("virtual.json", licensed);
        REQUIRE( other != nullptr );
        REQUIRE( std::string(batteur_get_beat_author(other)) == "Jane Doe" );
        REQUIRE( std::string(batteur_get_beat_license(other)) == "CC-BY-4.0" );
        REQUIRE( std::string(batteur_get_beat_source(other)) == "https://example.com" );
        REQUIRE( std::string(batteur_get_beat_comment(other)) == "Shortened" );
        batteur_free_beat(other);

        // Beats without them give empty strings
        REQUIRE( std::string(batteur_get_beat_author(beat)).empty() );
        REQUIRE( std::string(batteur_get_beat_license(beat)).empty() );
        REQUIRE( std::string(batteur_get_beat_source(beat)).empty() );
        REQUIRE( std::string(batteur_get_beat_comment(beat)).empty() );
    }

    SECTION("A signature that is not the default")
    {
        const char* oddMeter = R"({ "name": "Odd", "signature": [7, 8], "parts": [
            { "name": "Only", "sequence": { "notes": [
                { "time": 0.0, "duration": 0.25, "number": 36, "velocity": 0.5 } ] } } ] })";
        auto* odd = batteur_load_beat_from_string("virtual.json", oddMeter);
        REQUIRE( odd != nullptr );
        REQUIRE( batteur_get_time_numerator(odd) == 7 );
        REQUIRE( batteur_get_time_denominator(odd) == 8 );
        batteur_free_beat(odd);
    }

    SECTION("Out of range part indices")
    {
        REQUIRE( batteur_get_part_name(beat, -1) == nullptr );
        REQUIRE( batteur_get_part_name(beat, 2) == nullptr );
        REQUIRE( batteur_get_total_fills(beat, -1) == 0 );
        REQUIRE( batteur_get_total_fills(beat, 2) == 0 );
    }

    batteur_free_beat(beat);
}

TEST_CASE("[Wrapper] Part accents")
{
    auto* beat = batteur_load_beat_from_string("", R"({ "name": "Accents", "parts": [
        { "sequence": { "notes": [ [0, 0.25, 36, 0.8] ] }, "accent": { "number": 108, "velocity": 0.5 } },
        { "sequence": { "notes": [ [0, 0.25, 36, 0.8] ] } },
        { "sequence": { "notes": [ [0, 0.25, 36, 0.8] ] }, "accent": { "number": 200 } }
    ] })");
    REQUIRE( beat );
    REQUIRE( batteur_get_total_parts(beat) == 3 );

    uint8_t number { 49 };
    float velocity { 0.25f };
    // No accent, an invalid one, and parts that do not exist
    for (int part : { 1, 2, 3, -1 })
        REQUIRE( !batteur_get_part_accent(beat, part, &number, &velocity) );
    REQUIRE( !batteur_get_part_accent(nullptr, 0, &number, &velocity) );
    REQUIRE( number == 49 );
    REQUIRE( velocity == 0.25f );

    REQUIRE( batteur_get_part_accent(beat, 0, nullptr, nullptr) );
    REQUIRE( batteur_get_part_accent(beat, 0, &number, &velocity) );
    REQUIRE( number == 108 );
    REQUIRE( velocity == 0.5f );
    batteur_free_beat(beat);
}

TEST_CASE("[Wrapper] Loading a beat into a player")
{
    auto* beat = batteur_load_beat_from_string("virtual.json", testBeat);
    REQUIRE( beat != nullptr );
    auto* player = batteur_new();
    REQUIRE( player != nullptr );
    REQUIRE( batteur_get_current_beat(player) == nullptr );

    // Without a beat, there is nothing to start
    batteur_start(player);
    batteur_tick(player, 256);
    REQUIRE( !batteur_playing(player) );

    REQUIRE( batteur_load(player, beat) );
    REQUIRE( batteur_get_current_beat(player) == beat );
    REQUIRE( batteur_get_tempo(player) == 120.0_a );
    REQUIRE( !batteur_playing(player) );
    REQUIRE( batteur_get_status(player) == BATTEUR_STOPPED );

    // A note callback is not required
    batteur_start(player);
    batteur_tick(player, 256);
    REQUIRE( batteur_playing(player) );
    batteur_note_cb(player, nullptr, nullptr);
    batteur_tick(player, 48000);
    REQUIRE( batteur_playing(player) );

    REQUIRE( !batteur_load(player, nullptr) );
    REQUIRE( !batteur_load(nullptr, beat) );

    // The beat tempo is only a starting point
    batteur_set_tempo(player, 85.0);
    REQUIRE( batteur_get_tempo(player) == 85.0_a );

    batteur_free(player);
    batteur_free_beat(beat);
}

TEST_CASE("[Wrapper] Beats that fail to load come back as null")
{
    // The C++ tests cover which inputs are rejected and why; these only
    // check that a failure crosses the wrapper as a null handle.
    const auto text = GENERATE(as<std::string> {},
        R"({ "name": "No parts", "parts": [] })",
        R"({ "name": "No parts" })",
        R"({ "name": null, "parts": [] })",
        R"({ "name": 123, "parts": [] })",
        "{");

    CAPTURE( text );
    REQUIRE( batteur_load_beat_from_string("virtual.json", text.c_str()) == nullptr );
    REQUIRE( batteur_load_beat_from_string(nullptr, testBeat) == nullptr );
    REQUIRE( batteur_load_beat_from_string("virtual.json", nullptr) == nullptr );

    REQUIRE( batteur_load_beat("this_file_does_not_exist.json") == nullptr );
}
