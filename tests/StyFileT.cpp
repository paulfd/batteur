// The style files used here are written by tests/files/make_test_styles.py
#include "BeatDescription.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <algorithm>
#include <string>
#include <tuple>

using Catch::Approx;

namespace {

fs::path testFiles()
{
    return fs::current_path() / "tests/files/";
}

std::unique_ptr<batteur::BeatDescription> loadStyle(const std::string& filename)
{
    std::error_code ec;
    auto beat = batteur::BeatDescription::buildFromFile(testFiles() / filename, ec);
    REQUIRE( !ec );
    REQUIRE( beat != nullptr );
    return beat;
}

const batteur::Note* findNote(const batteur::Sequence& sequence, uint8_t number, double timestamp)
{
    const auto it = std::find_if(sequence.begin(), sequence.end(),
        [number, timestamp](const batteur::Note& note) {
            return note.number == number && note.timestamp == Approx(timestamp);
        });
    return it == sequence.end() ? nullptr : &*it;
}

bool hasNote(const batteur::Sequence& sequence, uint8_t number)
{
    return std::any_of(sequence.begin(), sequence.end(),
        [number](const batteur::Note& note) { return note.number == number; });
}

}

TEST_CASE("[Sty] Read a Yamaha style file")
{
    const auto beat = loadStyle("test_style.sty");

    SECTION("Global settings")
    {
        REQUIRE( beat->name == "Test Style" );
        REQUIRE( beat->group == "Yamaha" );
        REQUIRE( beat->bpm == Approx(120.0) );
        REQUIRE( beat->quartersPerBar == Approx(4.0) );
        REQUIRE( beat->signature.num == 4 );
        REQUIRE( beat->signature.denom == 4 );
    }

    SECTION("Intro")
    {
        REQUIRE( beat->intro.has_value() );
        const auto& intro = *beat->intro;
        REQUIRE( intro.size() == 3 );

        const auto first = findNote(intro, 36, 0.0);
        REQUIRE( first != nullptr );
        REQUIRE( first->duration == Approx(1.0) );
        REQUIRE( first->velocity == Approx(100.0 / 127.0) );

        const auto second = findNote(intro, 38, 1.0);
        REQUIRE( second != nullptr );
        REQUIRE( second->duration == Approx(1.0) );
        REQUIRE( second->velocity == Approx(80.0 / 127.0) );

        REQUIRE( findNote(intro, 36, 3.0) != nullptr );
    }

    SECTION("Parts and fills")
    {
        REQUIRE( beat->parts.size() == 2 );

        const auto& mainA = beat->parts[0];
        REQUIRE( mainA.name == "Main A" );
        REQUIRE( mainA.mainLoop.size() == 8 );
        // Two bars of drums, timestamps relative to the section start
        REQUIRE( batteur::barCount(mainA.mainLoop, 4.0) == 2 );
        REQUIRE( findNote(mainA.mainLoop, 36, 0.0) != nullptr );
        REQUIRE( findNote(mainA.mainLoop, 42, 1.0) != nullptr );
        REQUIRE( findNote(mainA.mainLoop, 38, 4.0) != nullptr );
        REQUIRE( findNote(mainA.mainLoop, 42, 7.0) != nullptr );
        for (const auto& note : mainA.mainLoop)
            REQUIRE( note.duration == Approx(0.5) );

        REQUIRE( mainA.fills.size() == 1 );
        const auto& fill = mainA.fills[0];
        REQUIRE( fill.size() == 3 );
        REQUIRE( findNote(fill, 48, 0.0) != nullptr );
        REQUIRE( findNote(fill, 45, 0.5) != nullptr );
        REQUIRE( findNote(fill, 38, 1.0) != nullptr );

        const auto& mainB = beat->parts[1];
        REQUIRE( mainB.name == "Main B" );
        REQUIRE( mainB.mainLoop.size() == 5 );
        REQUIRE( mainB.fills.empty() );
        // Snare and crash hit together on the last beat
        REQUIRE( findNote(mainB.mainLoop, 38, 3.0) != nullptr );
        REQUIRE( findNote(mainB.mainLoop, 49, 3.0) != nullptr );
    }

    SECTION("Ending")
    {
        REQUIRE( beat->ending.has_value() );
        const auto& ending = *beat->ending;
        REQUIRE( ending.size() == 2 );

        const auto crash = findNote(ending, 49, 0.0);
        REQUIRE( crash != nullptr );
        REQUIRE( crash->duration == Approx(4.0) );
        REQUIRE( findNote(ending, 36, 0.0) != nullptr );
    }

    SECTION("Sequences last as long as their section, rounded up to whole bars")
    {
        REQUIRE( beat->intro->bars == 1.0 );
        REQUIRE( beat->parts[0].mainLoop.bars == 2.0 );
        REQUIRE( beat->parts[0].fills[0].bars == 1.0 );
        // Main B lasts a bar and a half
        REQUIRE( beat->parts[1].mainLoop.bars == 2.0 );
        REQUIRE( beat->ending->bars == 1.0 );
    }
}

TEST_CASE("[Sty] Only the rhythm channels are kept")
{
    const auto beat = loadStyle("test_style_multichannel.sty");
    REQUIRE( beat->parts.size() == 1 );
    const auto& mainA = beat->parts[0].mainLoop;

    // Rhythm Main (MIDI channel 10): kick and snare
    REQUIRE( findNote(mainA, 36, 0.0) != nullptr );
    REQUIRE( findNote(mainA, 38, 2.0) != nullptr );
    REQUIRE( findNote(mainA, 36, 4.0) != nullptr );
    REQUIRE( findNote(mainA, 38, 6.0) != nullptr );

    // Rhythm Sub (MIDI channel 9): hi-hats
    REQUIRE( findNote(mainA, 42, 0.0) != nullptr );
    REQUIRE( findNote(mainA, 42, 7.0) != nullptr );

    // Other channels are accompaniment parts, even when their notes are in
    // the GM percussion range
    REQUIRE( !hasNote(mainA, 24) );
    REQUIRE( !hasNote(mainA, 28) );
    REQUIRE( !hasNote(mainA, 60) );
    REQUIRE( !hasNote(mainA, 65) );
}

TEST_CASE("[Sty] XG drum sounds with a GM counterpart are folded into the GM range")
{
    const auto beat = loadStyle("test_style_multichannel.sty");
    const auto& mainA = beat->parts[0].mainLoop;

    // Brush Slap is played by the acoustic snare
    REQUIRE( findNote(mainA, 38, 1.0) != nullptr );
    REQUIRE( !hasNote(mainA, 27) );
    // Hi Q has no GM counterpart
    REQUIRE( findNote(mainA, 15, 0.5) != nullptr );
}

TEST_CASE("[Sty] The tempo is the one the style starts with")
{
    // The ending slows down to 60 bpm
    const auto beat = loadStyle("test_style_multichannel.sty");
    REQUIRE( beat->bpm == Approx(120.0) );
    REQUIRE( beat->ending.has_value() );
    REQUIRE( findNote(*beat->ending, 49, 0.0) != nullptr );
}

TEST_CASE("[Sty] Quiet styles are brought to the loudness of the built-in beats")
{
    const auto beat = loadStyle("test_style_multichannel.sty");

    std::vector<batteur::Note> notes { beat->parts[0].mainLoop };
    notes.insert(notes.end(), beat->ending->begin(), beat->ending->end());
    float sum { 0.0f };
    for (const auto& note : notes)
        sum += note.velocity;

    REQUIRE( sum / notes.size() == Approx(0.72) );
}

TEST_CASE("[Sty] The CASM chunk decides which channels hold the rhythm parts")
{
    // Same music as test_style_multichannel.sty, but the CASM chunk routes
    // MIDI channel 3 to the Rhythm Main part and channel 9 to the bass
    const auto beat = loadStyle("test_style_casm.sty");
    REQUIRE( beat->parts.size() == 1 );
    const auto& mainA = beat->parts[0].mainLoop;

    REQUIRE( findNote(mainA, 36, 0.0) != nullptr );
    REQUIRE( findNote(mainA, 60, 0.0) != nullptr );
    REQUIRE( !hasNote(mainA, 42) );
    REQUIRE( !hasNote(mainA, 15) );
}

TEST_CASE("[Sty] Time signatures")
{
    std::string filename;
    double quartersPerBar;
    int numerator;
    int denominator;
    std::tie(filename, quartersPerBar, numerator, denominator) = GENERATE(table<std::string, double, int, int>({
        { "test_style_2_2.sty", 4.0, 2, 2 },
        { "test_style_6_8.sty", 3.0, 6, 8 },
        { "test_style_7_8.sty", 3.5, 7, 8 },
    }));

    const auto beat = loadStyle(filename);
    REQUIRE( beat->quartersPerBar == Approx(quartersPerBar) );
    REQUIRE( beat->signature.num == numerator );
    REQUIRE( beat->signature.denom == denominator );
    // The main section is a single bar
    REQUIRE( batteur::barCount(beat->parts[0].mainLoop, beat->quartersPerBar) == 1 );
}

TEST_CASE("[Sty] Sections")
{
    const auto beat = loadStyle("test_style_sections.sty");

    SECTION("Without a style name the beat is named after the file")
    {
        REQUIRE( beat->name == "test_style_sections" );
        REQUIRE( beat->bpm == Approx(100.0) );
    }

    SECTION("The first intro with drums is kept")
    {
        REQUIRE( beat->intro.has_value() );
        REQUIRE( beat->intro->size() == 1 );
        REQUIRE( findNote(*beat->intro, 49, 0.0) != nullptr );
    }

    SECTION("Mains without drums are not parts")
    {
        REQUIRE( beat->parts.size() == 2 );
        REQUIRE( beat->parts[0].name == "Main A" );
        REQUIRE( beat->parts[1].name == "Main B" );
    }

    SECTION("Sections keep their silent bars")
    {
        // Main A has drums in its first bar only
        REQUIRE( batteur::barCount(beat->parts[0].mainLoop, 4.0) == 2 );
        REQUIRE( batteur::barCount(beat->parts[1].mainLoop, 4.0) == 1 );
    }

    SECTION("Fills go to their part wherever they are in the file")
    {
        // Fill In BB comes before Main B, and Fill In CC has no part to go to
        REQUIRE( beat->parts[0].fills.empty() );
        REQUIRE( beat->parts[1].fills.size() == 1 );
        REQUIRE( findNote(beat->parts[1].fills[0], 47, 0.0) != nullptr );
        REQUIRE( findNote(beat->parts[1].fills[0], 45, 2.0) != nullptr );
    }

    SECTION("Fills leading to another part are transitions")
    {
        REQUIRE( !beat->parts[0].transition );
        REQUIRE( beat->parts[1].transition.has_value() );
        REQUIRE( findNote(*beat->parts[1].transition, 50, 0.0) != nullptr );
        REQUIRE( findNote(*beat->parts[1].transition, 49, 3.0) != nullptr );
    }

    SECTION("Ending")
    {
        REQUIRE( beat->ending.has_value() );
        REQUIRE( findNote(*beat->ending, 49, 0.0) != nullptr );
    }
}

TEST_CASE("[Sty] Style file errors")
{
    std::error_code ec;

    SECTION("Nonexistent file")
    {
        const auto beat = batteur::BeatDescription::buildFromFile(testFiles() / "nonexistent.sty", ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::NonexistentFile );
    }

    SECTION("A plain MIDI file has no style sections")
    {
        const auto beat = batteur::BeatDescription::buildFromFile(testFiles() / "test_file_1.mid", ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::InvalidStyleFile );
    }
}
