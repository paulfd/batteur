#include "FileReadingHelpers.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <algorithm>
#include <string>

using namespace Catch::literals;
using Catch::Approx;
using namespace nlohmann;

namespace {

fs::path testFiles()
{
    return fs::current_path() / "tests/files/";
}

tl::expected<batteur::Sequence, ReadingError> read(const char* text)
{
    return readSequence(json::parse(text), testFiles());
}

bool sortedByTimestamp(const batteur::Sequence& sequence)
{
    return std::is_sorted(sequence.begin(), sequence.end(),
        [](const batteur::Note& lhs, const batteur::Note& rhs) {
            return lhs.timestamp < rhs.timestamp;
        });
}

}

TEST_CASE("[Files] BPM")
{
    SECTION("Rejected values")
    {
        std::string input;
        BPMError error;
        std::tie(input, error) = GENERATE(table<std::string, BPMError>({
            { "null", BPMError::NotPresent },
            { "\"wat\"", BPMError::NotANumber },
            { "\"5.4\"", BPMError::NotANumber },
            { "-5.4", BPMError::Negative },
            { "0", BPMError::Negative },
        }));

        CAPTURE( input );
        const auto bpm = checkBPM(json::parse(input));
        REQUIRE( !bpm.has_value() );
        REQUIRE( bpm.error() == error );
    }

    SECTION("Accepted values")
    {
        REQUIRE( checkBPM("5.4"_json).value() == 5.4_a );
        REQUIRE( checkBPM("120"_json).value() == 120.0_a );
    }
}

TEST_CASE("[Files] QuartersPerBar")
{
    SECTION("Rejected values")
    {
        std::string input;
        QuartersPerBarError error;
        std::tie(input, error) = GENERATE(table<std::string, QuartersPerBarError>({
            { "null", QuartersPerBarError::NotPresent },
            { "\"wat\"", QuartersPerBarError::NotANumber },
            { "\"5.4\"", QuartersPerBarError::NotANumber },
            { "-5", QuartersPerBarError::Negative },
            { "0", QuartersPerBarError::Zero },
        }));

        CAPTURE( input );
        const auto qpb = checkQuartersPerBar(json::parse(input));
        REQUIRE( !qpb.has_value() );
        REQUIRE( qpb.error() == error );
    }

    SECTION("Accepted values")
    {
        REQUIRE( checkQuartersPerBar("4"_json).value() == 4.0_a );
        REQUIRE( checkQuartersPerBar("3.5"_json).value() == 3.5_a );
    }
}

TEST_CASE("[Files] ReadSequence errors")
{
    std::string input;
    ReadingError error;
    std::tie(input, error) = GENERATE(table<std::string, ReadingError>({
        { "null", ReadingError::NotPresent },
        { "{}", ReadingError::NotPresent },
        // Neither a "filename" nor a "notes" key
        { R"({"filenam": "wat"})", ReadingError::NotPresent },
        { R"({"filename": "nonexistent_file.midi"})", ReadingError::MidiFileError },
        { R"({"filename": "test_file_1.mid", "ignore_bars": -4})", ReadingError::WrongIgnoreBars },
        { R"({"filename": "test_file_1.mid", "bars": -4})", ReadingError::WrongBars },
        { R"({"filename": "test_file_3.mid", "bars": 0})", ReadingError::ZeroBars },
        { R"({"notes": [{ "time": 0.0, "duration": 0.5, "number": 36, "velocity": 0.5 }], "bars": 1.5})", ReadingError::WrongBars },
        { R"({"notes": [{ "time": 0.0, "duration": 0.5, "number": 36, "velocity": 0.5 }], "bars": 0})", ReadingError::ZeroBars },
        // Everything in the file is ignored, or falls outside the kept bars
        { R"({"filename": "test_file_1.mid", "ignore_bars": 60})", ReadingError::NoDataRead },
        { R"({"filename": "test_file_2.mid", "ignore_bars": 1, "bars": 1})", ReadingError::NoDataRead },
    }));

    CAPTURE( input );
    const auto f = read(input.c_str());
    REQUIRE( !f.has_value() );
    REQUIRE( f.error() == error );
}

TEST_CASE("[Files] ReadMidiFile")
{
    std::string input;
    size_t noteCount;
    double bars;
    std::tie(input, noteCount, bars) = GENERATE(table<std::string, size_t, double>({
        { R"({"filename": "test_file_1.mid"})", 5, 2 },
        { R"({"filename": "test_file_1.mid", "ignore_bars": 1})", 4, 1 },
        { R"({"filename": "test_file_2.mid"})", 5, 4 },
        { R"({"filename": "test_file_3.mid"})", 16, 4 },
    }));

    CAPTURE( input );
    const auto f = read(input.c_str());
    REQUIRE( f.has_value() );
    REQUIRE( f->size() == noteCount );
    REQUIRE( batteur::barCount(*f, 4) == bars );
    // Timestamps come out of the sequencer in order
    REQUIRE( sortedByTimestamp(*f) );
}

TEST_CASE("[Files] Sequences can end with silent bars")
{
    SECTION("Note lists")
    {
        const auto f = read(R"({
            "notes": [{ "time": 0.0, "duration": 0.5, "number": 36, "velocity": 0.5 }],
            "bars": 2
        })");
        REQUIRE( f.has_value() );
        REQUIRE( f->bars == 2u );
        REQUIRE( batteur::barCount(*f, 4) == 2 );
    }

    SECTION("MIDI files last the bars they are cut to")
    {
        const auto f = read(R"({"filename": "test_file_1.mid", "bars": 3})");
        REQUIRE( f.has_value() );
        REQUIRE( batteur::barCount(*f, 4) == 3 );
    }

    SECTION("Without an explicit length")
    {
        const auto f = read(R"({"filename": "test_file_1.mid"})");
        REQUIRE( f.has_value() );
        REQUIRE( f->bars == 0u );
    }
}

TEST_CASE("[Files] ReadMidiFile bar selection")
{
    const auto whole = read(R"({"filename": "test_file_3.mid"})");
    REQUIRE( whole.has_value() );

    SECTION("Keeping the first bars only")
    {
        const auto twoBars = read(R"({"filename": "test_file_3.mid", "bars": 2})");
        REQUIRE( twoBars.has_value() );
        REQUIRE( batteur::barCount(*twoBars, 4) == 2 );
        REQUIRE( twoBars->size() < whole->size() );
    }

    SECTION("Ignoring and keeping bars")
    {
        const auto f = read(
            R"({"filename": "test_file_3.mid", "ignore_bars": 1, "bars": 2})");
        REQUIRE( f.has_value() );
        REQUIRE( batteur::barCount(*f, 4) == 2 );

        // Compare against the original notes in bars 2 and 3, not just
        // against zero: omitting the timestamp shift must fail this test.
        size_t index = 0;
        for (const auto& note : *whole) {
            if (note.timestamp < 4.0 || note.timestamp > 12.0)
                continue;
            REQUIRE( index < f->size() );
            REQUIRE( (*f)[index].number == note.number );
            REQUIRE( (*f)[index].timestamp == Approx(note.timestamp - 4.0) );
            ++index;
        }
        REQUIRE( index == f->size() );
    }
}

TEST_CASE("[Files] Note offs written as zero velocity note ons")
{
    const auto f = read(R"({"filename": "velocity_zero.mid"})");
    REQUIRE( f.has_value() );
    REQUIRE( f->size() == 3 );

    REQUIRE( (*f)[0].number == 36 );
    REQUIRE( (*f)[0].timestamp == 0.0_a );
    REQUIRE( (*f)[0].duration == 1.0_a );

    // The middle note uses a real note off and behaves identically
    REQUIRE( (*f)[1].number == 38 );
    REQUIRE( (*f)[1].timestamp == 1.0_a );
    REQUIRE( (*f)[1].duration == 1.0_a );

    REQUIRE( (*f)[2].number == 42 );
    REQUIRE( (*f)[2].timestamp == 2.0_a );
    REQUIRE( (*f)[2].duration == 2.0_a );

    REQUIRE( batteur::barCount(*f, 4) == 1 );
}

TEST_CASE("[Files] ReadAccent")
{
    const auto full = readAccent(R"({ "number": 108, "velocity": 0.5 })"_json);
    REQUIRE( full );
    REQUIRE( full->number == 108 );
    REQUIRE( full->velocity == 0.5f );

    const auto noVelocity = readAccent(R"({ "number": 49 })"_json);
    REQUIRE( noVelocity );
    REQUIRE( noVelocity->velocity == batteur::Accent::defaultVelocity );

    REQUIRE( readAccent(R"({ "velocity": 0.5 })"_json).error() == ReadingError::NotPresent );
    REQUIRE( readAccent(R"(49)"_json).error() == ReadingError::NotPresent );
    for (const char* number : { "128", "256", "-1", "-200", "4294967296", "49.5", "\"49\"" })
        REQUIRE( readAccent(nlohmann::json::parse(std::string("{ \"number\": ") + number + " }")).error()
            == ReadingError::WrongNoteNumber );
    for (const char* velocity : { "0", "-0.5", "1.5", "\"loud\"" })
        REQUIRE( readAccent(nlohmann::json::parse(std::string("{ \"number\": 49, \"velocity\": ") + velocity + " }")).error()
            == ReadingError::WrongNoteValue );
}

TEST_CASE("[Files] ReadSequenceByName")
{
    const auto j = R"({
        "intro": { "filename": "test_file_1.mid" },
        "empty": {}
    })"_json;

    SECTION("Existing key")
    {
        const auto f = readSequenceByName(j, testFiles(), "intro");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 5 );
    }

    SECTION("Everything else reads as absent")
    {
        const auto name = GENERATE(as<std::string> {},
            "ending", // missing key
            "", // no name at all
            "empty"); // present, but holds no sequence

        CAPTURE( name );
        const auto f = readSequenceByName(j, testFiles(), name);
        REQUIRE( !f.has_value() );
        REQUIRE( f.error() == ReadingError::NotPresent );
    }

    SECTION("Null JSON")
    {
        const auto f = readSequenceByName(json {}, testFiles(), "intro");
        REQUIRE( !f.has_value() );
        REQUIRE( f.error() == ReadingError::NotPresent );
    }
}

TEST_CASE("[Files] ReadNoteList")
{
    SECTION("A well formed note list")
    {
        const auto f = read(R"({"notes": [
            { "time": 0.0, "duration": 0.25, "number": 36, "velocity": 0.5 },
            { "time": 1.5, "duration": 0.125, "number": 42, "velocity": 1.0 }
        ]})");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 2 );
        REQUIRE( (*f)[0].timestamp == 0.0_a );
        REQUIRE( (*f)[0].duration == 0.25_a );
        REQUIRE( (*f)[0].number == 36 );
        REQUIRE( (*f)[0].velocity == 0.5_a );
        REQUIRE( (*f)[1].timestamp == 1.5_a );
        REQUIRE( (*f)[1].number == 42 );
    }

    SECTION("Notes are sorted by timestamp")
    {
        const auto f = read(R"({"notes": [
            { "time": 2.0, "duration": 0.25, "number": 36, "velocity": 0.5 },
            { "time": 0.5, "duration": 0.25, "number": 38, "velocity": 0.5 },
            { "time": 1.0, "duration": 0.25, "number": 42, "velocity": 0.5 }
        ]})");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 3 );
        REQUIRE( (*f)[0].number == 38 );
        REQUIRE( (*f)[1].number == 42 );
        REQUIRE( (*f)[2].number == 36 );
    }

    SECTION("A well formed note list using array format")
    {
        const auto f = read(R"({"notes": [
            [0.0, 0.25, 36, 0.5],
            [1.5, 0.125, 42, 1.0]
        ]})");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 2 );
        REQUIRE( (*f)[0].timestamp == 0.0_a );
        REQUIRE( (*f)[0].duration == 0.25_a );
        REQUIRE( (*f)[0].number == 36 );
        REQUIRE( (*f)[0].velocity == 0.5_a );
        REQUIRE( (*f)[1].timestamp == 1.5_a );
        REQUIRE( (*f)[1].duration == 0.125_a );
        REQUIRE( (*f)[1].number == 42 );
        REQUIRE( (*f)[1].velocity == 1.0_a );
    }

    SECTION("Array format accepts integer time and duration")
    {
        const auto f = read(R"({"notes": [
            [0, 1, 36, 0.5],
            [2, 1, 42, 1]
        ]})");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 2 );
        REQUIRE( (*f)[0].timestamp == 0.0_a );
        REQUIRE( (*f)[0].duration == 1.0_a );
        REQUIRE( (*f)[1].timestamp == 2.0_a );
        REQUIRE( (*f)[1].velocity == 1.0_a );
    }

    SECTION("Mixed object and array formats")
    {
        const auto f = read(R"({"notes": [
            { "time": 0.0, "duration": 0.25, "number": 36, "velocity": 0.5 },
            [1.5, 0.125, 42, 1.0]
        ]})");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 2 );
        REQUIRE( (*f)[0].number == 36 );
        REQUIRE( (*f)[1].number == 42 );
    }

    SECTION("Array format notes are sorted by timestamp")
    {
        const auto f = read(R"({"notes": [
            [2.0, 0.25, 36, 0.5],
            [0.5, 0.25, 38, 0.5],
            [1.0, 0.25, 42, 0.5]
        ]})");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 3 );
        REQUIRE( (*f)[0].number == 38 );
        REQUIRE( (*f)[1].number == 42 );
        REQUIRE( (*f)[2].number == 36 );
    }

    SECTION("Object format accepts integer time, duration and velocity")
    {
        const auto f = read(R"({"notes": [
            { "time": 0, "duration": 1, "number": 36, "velocity": 1 }
        ]})");
        REQUIRE( f.has_value() );
        REQUIRE( f->size() == 1 );
        REQUIRE( (*f)[0].timestamp == 0.0_a );
        REQUIRE( (*f)[0].duration == 1.0_a );
        REQUIRE( (*f)[0].number == 36 );
        REQUIRE( (*f)[0].velocity == 1.0_a );
    }

    SECTION("Rejected note lists")
    {
        std::string notes;
        ReadingError error;
        std::tie(notes, error) = GENERATE(table<std::string, ReadingError>({
            { R"({ "time": 0.0 })", ReadingError::WrongNoteListFormat }, // not an array
            { "[]", ReadingError::NoDataRead },
            { R"([{ "duration": 0.25, "number": 36, "velocity": 0.5 }])",
                ReadingError::WrongTimeFormat }, // missing time
            { R"([{ "time": "hello", "duration": 0.25, "number": 36, "velocity": 0.5 }])",
                ReadingError::WrongTimeFormat }, // non-numeric time
            { R"([{ "time": -1.0, "duration": 0.25, "number": 36, "velocity": 0.5 }])",
                ReadingError::WrongTimeFormat },
            { R"([{ "time": 0.0, "number": 36, "velocity": 0.5 }])",
                ReadingError::WrongNoteDuration }, // missing duration
            { R"([{ "time": 0.0, "duration": "hello", "number": 36, "velocity": 0.5 }])",
                ReadingError::WrongNoteDuration }, // non-numeric duration
            { R"([{ "time": 0.0, "duration": -0.25, "number": 36, "velocity": 0.5 }])",
                ReadingError::WrongNoteDuration },
            { R"([{ "time": 0.0, "duration": 0.25, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // missing number
            { R"([{ "time": 0.0, "duration": 0.25, "number": 36.5, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // fractional number
            { R"([{ "time": 0.0, "duration": 0.25, "number": -1, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // negative number
            { R"([{ "time": 0.0, "duration": 0.25, "number": -200, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // negative wraparound
            { R"([{ "time": 0.0, "duration": 0.25, "number": 128, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // just above MIDI max
            { R"([{ "time": 0.0, "duration": 0.25, "number": 200, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // out of range
            { R"([{ "time": 0.0, "duration": 0.25, "number": 256, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // uint8_t wraparound
            { R"([{ "time": 0.0, "duration": 0.25, "number": 300, "velocity": 0.5 }])",
                ReadingError::WrongNoteNumber }, // uint8_t wraparound
            { R"([{ "time": 0.0, "duration": 0.25, "number": 36 }])",
                ReadingError::WrongNoteValue }, // missing velocity
            { R"([{ "time": 0.0, "duration": 0.25, "number": 36, "velocity": "hello" }])",
                ReadingError::WrongNoteValue }, // non-numeric velocity
            // The first bad note aborts the whole list
            { R"([{ "time": 0.0, "duration": 0.25, "number": 36, "velocity": 0.5 },
                  { "time": 1.0, "duration": 0.25, "number": 36 }])",
                ReadingError::WrongNoteValue },
            // Array format rejections
            { R"([[0.0, 0.25, 36]])",
                ReadingError::WrongNoteListFormat }, // wrong array size (too few)
            { R"([[0.0, 0.25, 36, 0.5, 99]])",
                ReadingError::WrongNoteListFormat }, // wrong array size (too many)
            { R"([["hello", 0.25, 36, 0.5]])",
                ReadingError::WrongTimeFormat }, // non-numeric time
            { R"([[-1.0, 0.25, 36, 0.5]])",
                ReadingError::WrongTimeFormat }, // negative time
            { R"([[0.0, "hello", 36, 0.5]])",
                ReadingError::WrongNoteDuration }, // non-numeric duration
            { R"([[0.0, -0.25, 36, 0.5]])",
                ReadingError::WrongNoteDuration }, // negative duration
            { R"([[0.0, 0.25, 36.5, 0.5]])",
                ReadingError::WrongNoteNumber }, // fractional number
            { R"([[0.0, 0.25, -1, 0.5]])",
                ReadingError::WrongNoteNumber }, // negative number
            { R"([[0.0, 0.25, -200, 0.5]])",
                ReadingError::WrongNoteNumber }, // negative wraparound
            { R"([[0.0, 0.25, 128, 0.5]])",
                ReadingError::WrongNoteNumber }, // just above MIDI max
            { R"([[0.0, 0.25, 200, 0.5]])",
                ReadingError::WrongNoteNumber }, // number out of range
            { R"([[0.0, 0.25, 256, 0.5]])",
                ReadingError::WrongNoteNumber }, // uint8_t wraparound
            { R"([[0.0, 0.25, 300, 0.5]])",
                ReadingError::WrongNoteNumber }, // uint8_t wraparound
            { R"([[0.0, 0.25, 36, "hello"]])",
                ReadingError::WrongNoteValue }, // non-numeric velocity
            { R"([[0.0, 0.25, 36, 0.5], "not an object or array"])",
                ReadingError::WrongNoteListFormat }, // note is neither object nor array
        }));

        CAPTURE( notes );
        const auto f = read(("{\"notes\": " + notes + "}").c_str());
        REQUIRE( !f.has_value() );
        REQUIRE( f.error() == error );
    }
}
