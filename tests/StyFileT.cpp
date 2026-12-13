#include "BeatDescription.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>

using Catch::Approx;

namespace {

fs::path testFiles()
{
    return fs::current_path() / "tests/files/";
}

const batteur::Note* findNote(const batteur::Sequence& sequence, uint8_t number, double timestamp)
{
    const auto it = std::find_if(sequence.begin(), sequence.end(),
        [number, timestamp](const batteur::Note& note) {
            return note.number == number && note.timestamp == Approx(timestamp);
        });
    return it == sequence.end() ? nullptr : &*it;
}

}

TEST_CASE("[Sty] Read a Yamaha style file")
{
    std::error_code ec;
    const auto beat = batteur::BeatDescription::buildFromStyFile(testFiles() / "test_style.sty", ec);
    REQUIRE( !ec );
    REQUIRE( beat != nullptr );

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
}

TEST_CASE("[Sty] Multi-channel pro styles: percussion auto-detection and main tempo")
{
    std::error_code ec;
    const auto beat = batteur::BeatDescription::buildFromStyFile(testFiles() / "test_style_multichannel.sty", ec);
    REQUIRE( !ec );
    REQUIRE( beat != nullptr );

    SECTION("The main tempo wins over a closing ritardando")
    {
        // 120 bpm for the whole main section, 60 bpm only in the last bar
        REQUIRE( beat->bpm == Approx(120.0) );
    }

    SECTION("Notes come from both rhythm channels and percussion-like channels")
    {
        REQUIRE( beat->parts.size() == 1 );
        const auto& mainA = beat->parts[0].mainLoop;

        // Rhythm Main (MIDI channel 10): kick and snare
        const auto kick = findNote(mainA, 36, 0.0);
        REQUIRE( kick != nullptr );
        // This fixture's average velocity is below the built-in beats', so the
        // style loader boosts it (velocities are normalized, never lowered)
        REQUIRE( kick->velocity > 100.0f / 127.0f );
        REQUIRE( findNote(mainA, 38, 2.0) != nullptr );
        REQUIRE( findNote(mainA, 36, 4.0) != nullptr );
        REQUIRE( findNote(mainA, 38, 6.0) != nullptr );

        // Rhythm Sub (MIDI channel 9): hi-hat
        REQUIRE( findNote(mainA, 42, 0.0) != nullptr );
        REQUIRE( findNote(mainA, 42, 7.0) != nullptr );

        // A non-rhythm channel whose notes are all in the GM percussion range
        REQUIRE( findNote(mainA, 60, 0.0) != nullptr );

        // XG notes on the rhythm channels are folded into the GM range:
        // 27 -> 38 (snare), 15 -> 36 (kick)
        REQUIRE( findNote(mainA, 38, 1.0) != nullptr );
        REQUIRE( findNote(mainA, 36, 0.5) != nullptr );

        // Accompaniment channels are excluded: low bass notes, and high
        // notes on a channel that uses pitch bend
        for (const auto& note : mainA) {
            REQUIRE( note.number != 24 );
            REQUIRE( note.number != 28 );
            REQUIRE( note.number != 65 );
            REQUIRE( note.number != 15 ); // remapped to 36
            REQUIRE( note.number != 27 ); // remapped to 38
        }
    }

    SECTION("Ending")
    {
        REQUIRE( beat->ending.has_value() );
        REQUIRE( findNote(*beat->ending, 49, 0.0) != nullptr );
    }
}

TEST_CASE("[Sty] CASM drum part names decide the percussion channels")
{
    // Same music as test_style_multichannel.sty, but with a CASM section
    // naming only channels 8/9 as drum parts: the content-based fallback must
    // not add the accompaniment channel 2.
    std::error_code ec;
    const auto beat = batteur::BeatDescription::buildFromStyFile(testFiles() / "test_style_casm.sty", ec);
    REQUIRE( !ec );
    REQUIRE( beat != nullptr );
    REQUIRE( beat->parts.size() == 1 );

    const auto& mainA = beat->parts[0].mainLoop;
    REQUIRE( findNote(mainA, 36, 0.0) != nullptr );
    REQUIRE( findNote(mainA, 42, 0.0) != nullptr );
    REQUIRE( findNote(mainA, 38, 1.0) != nullptr ); // remapped from XG note 27

    for (const auto& note : mainA)
        REQUIRE( note.number != 60 ); // channel 2 is not a CASM drum part
}

TEST_CASE("[Sty] buildFromFile dispatches .sty files to the style reader")
{
    std::error_code ec;
    const auto beat = batteur::BeatDescription::buildFromFile(testFiles() / "test_style.sty", ec);
    REQUIRE( !ec );
    REQUIRE( beat != nullptr );
    REQUIRE( beat->name == "Test Style" );
    REQUIRE( beat->parts.size() == 2 );

    SECTION(".prs pro styles share the same layout")
    {
        const auto prs = testFiles() / "test_style.prs";
        fs::copy_file(testFiles() / "test_style.sty", prs, fs::copy_options::overwrite_existing);
        const auto pro = batteur::BeatDescription::buildFromFile(prs, ec);
        REQUIRE( !ec );
        REQUIRE( pro != nullptr );
        REQUIRE( pro->name == "Test Style" );
        REQUIRE( pro->parts.size() == 2 );
        fs::remove(prs);
    }
}

TEST_CASE("[Sty] Style file errors")
{
    std::error_code ec;

    SECTION("Nonexistent file")
    {
        const auto beat = batteur::BeatDescription::buildFromStyFile(testFiles() / "nonexistent.sty", ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::NonexistentFile );
    }

    SECTION("Not a MIDI-based style file")
    {
        const auto beat = batteur::BeatDescription::buildFromStyFile(testFiles() / "sig1.json", ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::InvalidStyleFile );
    }

    SECTION("A plain MIDI file has no style sections")
    {
        const auto beat = batteur::BeatDescription::buildFromStyFile(testFiles() / "test_file_1.mid", ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::InvalidStyleFile );
    }
}
