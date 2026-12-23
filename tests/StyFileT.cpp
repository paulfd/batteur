// The style files used here are generated on the fly by tests/StyFixtures.cpp
#include "BeatDescription.h"
#include "StyFile.h"
#include "StyFixtures.h"
#include "YamahaKits.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

using Catch::Approx;

namespace {

fs::path testFiles()
{
    return fs::current_path() / "tests/files/";
}

std::unique_ptr<batteur::BeatDescription> loadStyle(const std::string& filename)
{
    std::error_code ec;
    auto beat = batteur::BeatDescription::buildFromFile(batteur_test::styleFixturePath(filename), ec);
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
        REQUIRE( beat->intro->bars == 1u );
        REQUIRE( beat->parts[0].mainLoop.bars == 2u );
        REQUIRE( beat->parts[0].fills[0].bars == 1u );
        // Main B lasts a bar and a half
        REQUIRE( beat->parts[1].mainLoop.bars == 2u );
        REQUIRE( beat->ending->bars == 1u );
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

TEST_CASE("[Sty] Brush tap swirls play the snare, plain swirls have no GM counterpart")
{
    REQUIRE( batteur::toGmPercussion(batteur::YamahaKit::Drums, 28) == 38 );
    REQUIRE( batteur::toGmPercussion(batteur::YamahaKit::Drums, 26) == 26 );
}

TEST_CASE("[Sty] A channel that does not set its volume plays at the GM default")
{
    const std::vector<uint8_t> data {
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
        'M', 'T', 'r', 'k', 0, 0, 0, 34,
        0, 0xB9, 7, 127, // channel 10 at full volume, nothing for channel 9
        0, 0xFF, 0x06, 6, 'M', 'a', 'i', 'n', ' ', 'A',
        0, 0x99, 38, 100,
        0, 0x98, 54, 100,
        96, 0x89, 38, 0,
        0, 0x88, 54, 0,
        0, 0xFF, 0x2F, 0
    };
    std::error_code ec;
    const auto beat = batteur::buildFromStyleData("volume.sty", data, ec);
    REQUIRE( !ec );
    REQUIRE( beat != nullptr );
    const auto snare = findNote(beat->parts[0].mainLoop, 38, 0.0);
    const auto tambourine = findNote(beat->parts[0].mainLoop, 54, 0.0);
    REQUIRE( snare != nullptr );
    REQUIRE( tambourine != nullptr );
    REQUIRE( tambourine->velocity == Approx(snare->velocity * 100.0f / 127.0f) );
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
        // There is no Fill In AB: the fill of Main B leads to it
        REQUIRE( beat->parts[0].transition.has_value() );
        REQUIRE( findNote(*beat->parts[0].transition, 47, 0.0) != nullptr );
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

    SECTION("A directory path fails as nonexistent")
    {
        const auto beat = batteur::BeatDescription::buildFromFile(testFiles(), ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::NonexistentFile );
    }

    SECTION("SMPTE time division is rejected")
    {
        const std::vector<uint8_t> smpte {
            'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0xE7, 0x28,
            'M', 'T', 'r', 'k', 0, 0, 0, 4, 0, 0xFF, 0x2F, 0x00
        };
        const auto beat = batteur::buildFromStyleData("smpte.sty", smpte, ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::InvalidStyleFile );
    }

    SECTION("Truncated header and CASM are rejected safely")
    {
        const std::vector<uint8_t> truncated { 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0 };
        const auto beat = batteur::buildFromStyleData("trunc.sty", truncated, ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::InvalidStyleFile );
    }

    SECTION("Intro-only style returns NoParts")
    {
        // Minimal SMF0 with Marker "Intro A", one drum note on ch 10, end of track
        const std::vector<uint8_t> introOnly {
            'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xE0,
            'M', 'T', 'r', 'k', 0, 0, 0, 22,
            0x00, 0xFF, 0x06, 0x07, 'I', 'n', 't', 'r', 'o', ' ', 'A',
            0x00, 0x99, 36, 100,
            0x60, 0x89, 36, 0,
            0x00, 0xFF, 0x2F, 0x00
        };
        const auto beat = batteur::buildFromStyleData("intro_only.sty", introOnly, ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::NoParts );
    }

    SECTION("Plain MIDI with non-section Main Theme marker is rejected")
    {
        const std::vector<uint8_t> mainTheme {
            'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xE0,
            'M', 'T', 'r', 'k', 0, 0, 0, 25,
            0x00, 0xFF, 0x06, 0x0A, 'M', 'a', 'i', 'n', ' ', 'T', 'h', 'e', 'm', 'e',
            0x00, 0x99, 36, 100,
            0x60, 0x89, 36, 0,
            0x00, 0xFF, 0x2F, 0x00
        };
        const auto beat = batteur::buildFromStyleData("theme.mid", mainTheme, ec);
        REQUIRE( beat == nullptr );
        REQUIRE( ec == batteur::BeatDescriptionError::InvalidStyleFile );
    }
}

TEST_CASE("[Sty] Per-section CASM routing")
{
    const auto beat = loadStyle("test_style_casm_sections.sty");

    // Intro B has a CSEG routing no rhythm channels, so Intro A wins
    REQUIRE( beat->intro.has_value() );
    REQUIRE( beat->intro->size() == 1 );
    REQUIRE( findNote(*beat->intro, 60, 0.0) != nullptr );
    REQUIRE( !hasNote(*beat->intro, 36) );

    // Main A routes channel 10 to Rhythm Main and channel 3 to bass
    REQUIRE( beat->parts.size() == 1 );
    REQUIRE( beat->parts[0].mainLoop.size() == 1 );
    REQUIRE( findNote(beat->parts[0].mainLoop, 36, 0.0) != nullptr );
    REQUIRE( !hasNote(beat->parts[0].mainLoop, 60) );
}

TEST_CASE("[Sty] Style edge cases")
{
    const auto beat = loadStyle("test_style_edge_cases.sty");

    SECTION("Initial signature is preserved despite mid-style 2/4 ending")
    {
        REQUIRE( beat->signature.num == 4 );
        REQUIRE( beat->signature.denom == 4 );
        REQUIRE( beat->quartersPerBar == Approx(4.0) );
    }

    SECTION("Intro A and Ending A are preferred over B")
    {
        REQUIRE( beat->intro.has_value() );
        REQUIRE( findNote(*beat->intro, 49, 0.0) != nullptr );
        REQUIRE( !hasNote(*beat->intro, 55) );

        REQUIRE( beat->ending.has_value() );
        REQUIRE( findNote(*beat->ending, 49, 0.0) != nullptr );
        REQUIRE( !hasNote(*beat->ending, 57) );
    }

    SECTION("Main parts are sorted A..D regardless of file order")
    {
        REQUIRE( beat->parts.size() == 4 );
        REQUIRE( beat->parts[0].name == "Main A" );
        REQUIRE( beat->parts[1].name == "Main B" );
        REQUIRE( beat->parts[2].name == "Main C" );
        REQUIRE( beat->parts[3].name == "Main D" );
    }

    SECTION("Fill In AB is a transition, Fill In BA is the break, and Fill In A (1 bar) is a fill")
    {
        REQUIRE( beat->parts[0].transition.has_value() );
        REQUIRE( findNote(*beat->parts[0].transition, 48, 0.0) != nullptr );
        REQUIRE( !beat->parts[1].transition.has_value() );

        REQUIRE( beat->breakFill.has_value() );
        REQUIRE( beat->breakFill->bars == 1u );
        REQUIRE( findNote(*beat->breakFill, 50, 0.0) != nullptr );
        // Main A has "Fill In A (1 bar)" (47); the others fall back to the break
        REQUIRE( beat->parts[0].fills.size() == 1 );
        REQUIRE( beat->parts[1].fills.size() == 1 );
        REQUIRE( beat->parts[2].fills.size() == 1 );
        REQUIRE( beat->parts[3].fills.size() == 1 );
        REQUIRE( findNote(beat->parts[1].fills[0], 50, 0.0) != nullptr );
        REQUIRE( findNote(beat->parts[0].fills[0], 47, 0.0) != nullptr );
    }

    SECTION("Overlapping notes on different channels or XG aliases preserve durations and CC 7 scales velocity")
    {
        const auto& mainA = beat->parts[0].mainLoop;
        const auto ch10Hit = findNote(mainA, 38, 0.0);
        const auto ch9Hit = findNote(mainA, 38, 0.5);
        REQUIRE( ch10Hit != nullptr );
        REQUIRE( ch9Hit != nullptr );
        REQUIRE( ch10Hit->duration == Approx(1.5) );
        REQUIRE( ch9Hit->duration == Approx(0.5) );
        // Rhythm1 CC 7 = 64 vs Rhythm2 CC 7 = 127
        REQUIRE( ch9Hit->velocity == Approx(ch10Hit->velocity * (64.0f / 127.0f)).margin(0.01) );

        const auto xgSnareSoft = findNote(mainA, 38, 2.0);
        const auto gmSnare = findNote(mainA, 38, 2.5);
        REQUIRE( xgSnareSoft != nullptr );
        REQUIRE( gmSnare != nullptr );
        REQUIRE( xgSnareSoft->duration == Approx(1.5) );
        REQUIRE( gmSnare->duration == Approx(0.5) );
    }

    SECTION("Note-off after next section marker at the same tick still closes the note")
    {
        const auto crash = findNote(beat->parts[0].mainLoop, 49, 2.0);
        REQUIRE( crash != nullptr );
        REQUIRE( crash->duration == Approx(2.0) );
    }

    SECTION("Extended XG drum foldings")
    {
        const auto& mainC = beat->parts[2].mainLoop;
        REQUIRE( findNote(mainC, 41, 0.0) != nullptr ); // Surdo Mute
        REQUIRE( findNote(mainC, 43, 0.5) != nullptr ); // Surdo Open
        REQUIRE( findNote(mainC, 39, 1.0) != nullptr ); // Finger Snap
        REQUIRE( findNote(mainC, 38, 1.5) != nullptr ); // Snare Roll
        REQUIRE( findNote(mainC, 75, 2.0) != nullptr ); // Castanet
    }
}

TEST_CASE("[Sty] Four part styles")
{
    const auto beat = loadStyle("test_style_four_parts.sty");
    REQUIRE( beat->parts.size() == 4 );

    SECTION("Transitions are the fills of the next part")
    {
        const uint8_t nextFill[] { 46, 47, 48, 45 };
        for (size_t i = 0; i < 4; ++i) {
            CAPTURE( i );
            const auto& transition = beat->parts[i].transition;
            REQUIRE( transition.has_value() );
            REQUIRE( transition->bars == 1u );
            REQUIRE( transition->size() == 1 );
            REQUIRE( findNote(*transition, nextFill[i], 0.0) != nullptr );
        }
    }

    SECTION("The break is kept out of the fills of each part")
    {
        REQUIRE( beat->breakFill.has_value() );
        REQUIRE( findNote(*beat->breakFill, 49, 0.0) != nullptr );
        for (size_t i = 0; i < 4; ++i) {
            CAPTURE( i );
            REQUIRE( beat->parts[i].fills.size() == 1 );
            REQUIRE( findNote(beat->parts[i].fills[0], static_cast<uint8_t>(45 + i), 0.0) != nullptr );
        }
    }

    SECTION("Layered hits are merged into the loudest, and flams are kept")
    {
        const auto& mainA = beat->parts[0].mainLoop;
        REQUIRE( mainA.size() == 4 );
        const auto kick = findNote(mainA, 36, 0.0);
        const auto snare = findNote(mainA, 38, 1.0);
        REQUIRE( kick != nullptr );
        REQUIRE( snare != nullptr );
        REQUIRE( snare->velocity == Approx(kick->velocity * 1.1f) );
        REQUIRE( snare->duration == Approx(0.5) );

        const auto grace = findNote(mainA, 40, 3.0 - 1.0 / 32.0);
        const auto main = findNote(mainA, 40, 3.0);
        REQUIRE( grace != nullptr );
        REQUIRE( main != nullptr );
        // The grace note ends before the hit it leads to
        REQUIRE( grace->duration == Approx(1.0 / 32.0) );
    }
}

TEST_CASE("[Sty] Rhythm parts are mapped according to their kit")
{
    const auto beat = loadStyle("test_style_kits.sty");
    REQUIRE( beat->parts.size() == 4 );
    for (const auto& part : beat->parts)
        REQUIRE( findNote(part.mainLoop, 36, 0.0) != nullptr );

    SECTION("Percussion kits have their own layout")
    {
        const auto& mainA = beat->parts[0].mainLoop;
        REQUIRE( mainA.size() == 3 );
        REQUIRE( findNote(mainA, 70, 1.0) != nullptr ); // Shaker, not a guiro
        REQUIRE( findNote(mainA, 63, 2.0) != nullptr ); // Open Hi Conga
    }

    SECTION("Melodic voices and sound effects are left out")
    {
        REQUIRE( beat->parts[1].mainLoop.size() == 1 );
        REQUIRE( beat->parts[3].mainLoop.size() == 1 );
    }

    SECTION("Sections start with the voices of the header")
    {
        const auto& mainC = beat->parts[2].mainLoop;
        REQUIRE( mainC.size() == 3 );
        REQUIRE( findNote(mainC, 54, 1.0) != nullptr ); // Tambourine
        REQUIRE( findNote(mainC, 38, 2.0) != nullptr );
    }
}

TEST_CASE("[Sty] Kit selection")
{
    using batteur::YamahaKit;
    using batteur::yamahaKit;
    REQUIRE( yamahaKit(8, {}, 0) == YamahaKit::Drums );
    REQUIRE( yamahaKit(8, 127, 0) == YamahaKit::Drums );
    REQUIRE( yamahaKit(8, 120, 0) == YamahaKit::Drums );
    REQUIRE( yamahaKit(8, 126, 39) == YamahaKit::Unsupported );
    REQUIRE( yamahaKit(8, 126, 40) == YamahaKit::Latin );
    REQUIRE( yamahaKit(8, 126, 44) == YamahaKit::Latin );
    REQUIRE( yamahaKit(8, 126, 45) == YamahaKit::Unsupported );
    REQUIRE( yamahaKit(8, 0, 0) == YamahaKit::Unsupported );
    REQUIRE( yamahaKit(8, 8, 1) == YamahaKit::Unsupported );
    REQUIRE( yamahaKit(9, 0, 0) == YamahaKit::Drums );

    // Every mapped note of a percussion kit is in the GM range, but the chimes
    for (int note = 0; note < 128; ++note) {
        CAPTURE( note );
        const auto number = batteur::toGmPercussion(YamahaKit::Latin, static_cast<uint8_t>(note));
        REQUIRE( (!number || (*number >= 35 && *number <= 81) || note == 84) );
        REQUIRE( !batteur::toGmPercussion(YamahaKit::Unsupported, static_cast<uint8_t>(note)) );
    }
}

TEST_CASE("[Sty] SMF Type 1 style file")
{
    const auto beat = loadStyle("test_style_smf1.sty");
    REQUIRE( beat->name == "SMF1 Style" );
    REQUIRE( beat->parts.size() == 1 );
    const auto kick = findNote(beat->parts[0].mainLoop, 36, 0.0);
    REQUIRE( kick != nullptr );
    REQUIRE( kick->duration == Approx(4.0) );
    REQUIRE( beat->ending.has_value() );
    REQUIRE( findNote(*beat->ending, 49, 0.0) != nullptr );
}

TEST_CASE("[Sty] Crash cymbals populate part accents")
{
    SECTION("Own sequences take precedence over ending fallback")
    {
        const auto beat = loadStyle("test_style.sty");
        REQUIRE( beat->parts.size() == 2 );
        REQUIRE( beat->parts[0].accent.has_value() );
        REQUIRE( beat->parts[1].accent.has_value() );
        REQUIRE( beat->parts[0].accent->number == 49 );
        REQUIRE( beat->parts[1].accent->number == 49 );

        const auto mainBCrash = findNote(beat->parts[1].mainLoop, 49, 3.0);
        const auto endingCrash = findNote(*beat->ending, 49, 0.0);
        REQUIRE( mainBCrash != nullptr );
        REQUIRE( endingCrash != nullptr );
        REQUIRE( beat->parts[0].accent->velocity == Approx(endingCrash->velocity) );
        REQUIRE( beat->parts[1].accent->velocity == Approx(mainBCrash->velocity) );
        REQUIRE( beat->parts[0].accent->velocity > 0.0f );
        REQUIRE( beat->parts[0].accent->velocity <= 1.0f );
        REQUIRE( beat->parts[1].accent->velocity > 0.0f );
        REQUIRE( beat->parts[1].accent->velocity <= 1.0f );
    }

    SECTION("Styles without crash cymbals leave part accents unset")
    {
        const auto beat = loadStyle("test_style_kits.sty");
        REQUIRE( beat->parts.size() == 4 );
        for (const auto& part : beat->parts)
            REQUIRE( !part.accent.has_value() );
    }
}

