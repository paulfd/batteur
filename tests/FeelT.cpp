// What the busyness, the intensity and the tightness do to a whole performance, from the
// beat file to the notes, through the C API. See Timeline.h for how to read the drawings,
// and VariedBeatT.cpp for the rules themselves.
//
// The drums are the characters with their MIDI number: `$` is a kick, `&` a snare, `*` a
// hi-hat and `1` a crash. The letters are other instruments.
#include "Timeline.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace batteur_test;

namespace {

std::string rock()
{
    return together("$...$$..",
                    "..&...&.",
                    "********");
}

/// The slider positions, from -1 to 1
struct Feel {
    float busyness { 0.0f };
    float intensity { 0.0f };
    float tightness { 0.0f };
};

void setFeel(Session& session, const Feel& feel)
{
    batteur_set_busyness(session.player(), feel.busyness);
    batteur_set_intensity(session.player(), feel.intensity);
    batteur_set_tightness(session.player(), feel.tightness);
}

/// Every hit, in the order of the eighth notes that they are the closest to
std::vector<std::pair<long, char>> onTheGrid(const Session& session)
{
    std::vector<std::pair<long, char>> hits;
    for (const auto& hit : session.hits())
        hits.push_back({ std::lround(hit.time * 2.0), hit.note });

    std::sort(hits.begin(), hits.end());
    return hits;
}

std::map<char, int> countHits(const Session& session)
{
    std::map<char, int> counts;
    for (const auto& hit : session.hits())
        ++counts[hit.note];

    return counts;
}

/// Moves the intensity and the tightness, and the busyness if asked for, all the time
class RestlessHand {
public:
    explicit RestlessHand(bool movesBusyness = false)
        : movesBusyness(movesBusyness)
    {
    }

    void playUntil(Session& session, double quarters, double step = 0.03)
    {
        for (; time < quarters; time = std::min(quarters, time + step)) {
            session.playUntil(time);
            setFeel(session, { movesBusyness ? position() : 0.0f, position(), position() });
        }
        session.playUntil(quarters);
    }

private:
    float position() { return static_cast<float>(random() % 201) / 100.0f - 1.0f; }

    bool movesBusyness;
    std::mt19937 random { 1 };
    double time { 0.0 };
};

std::vector<std::string> bundledBeats()
{
    std::vector<std::string> beats;
    for (const auto& entry : std::filesystem::directory_iterator("beats")) {
        if (entry.path().extension() != ".json")
            continue;

        std::ifstream file { entry.path() };
        beats.push_back({ std::istreambuf_iterator<char>(file), {} });
    }
    REQUIRE( !beats.empty() );
    return beats;
}

}

TEST_CASE("[Feel] The busyness changes the loop from the next hit on")
{
    // Right after the second beat, then after the third one of the next bar
    CHECK( play(Beat().part(rock()), "S.<.....|....=...|........")
        == together(                 "$...$...|$...$$..|$...$$..",
                                     "..&...&.|..&...&.|..&...&.",
                                     "***.*.*.|*.*.****|********") );
}

TEST_CASE("[Feel] The busyness can be set before the start, and is kept after a stop")
{
    CHECK( play(Beat().part("********"), "<.......|S.......|........")
                                      == "........|*.*.*.*.|*.*.*.*." );
    CHECK( play(Beat().part("********"), "S.<.....|..E.....|........|S.......")
                                      == "***.*.*.|*.*.*.*.|........|*.*.*.*." );
}

TEST_CASE("[Feel] The busyness leaves the intro, the ending and the eighth notes of the fills as they are")
{
    // Only the loops lose their offbeats
    const auto beat = Beat()
        .intro("*.******").part("********").fill("**.*****").transition("****.***")
        .part("********").breakFill("***.****").ending("*****.**");
    CHECK( play(beat, "<.......|S.......|.......F|........|.......N|........|.......B|........|.......E|........|........")
                   == "........|*.******|*.*.*.*.|**.*****|*.*.*.*.|****.***|*.*.*.*.|***.****|*.*.*.*.|*****.**|........" );
}

TEST_CASE("[Feel] The sequences follow each other in the same way, whatever the sliders do")
{
    // Each hit stays the closest to its eighth note, and there is no other one
    const auto drums = [](const std::string& drawing) {
        auto hats = drawing;
        std::replace_if(hats.begin(), hats.end(), [](char c) { return c != '|'; }, '*');
        return together({ drawing, hats });
    };
    const auto beat = Beat()
        .intro(drums("....$.&.")).ending(drums("1...&&$."))
        .part(drums("$.&.$$&.|$.&.$.&&")).fill(drums("..abcde.")).transition(drums("fghi$$&&"))
        .part(drums("$$&.$.&.")).fill(wholeBars(drums("....mnop"))).breakFill(drums("$.......|q.rstuvw"));
    const Settings allSettings[] { {}, { 64 }, { 1000, 44100.0, 97.3 }, { 512, 96000.0, 240.0 } };
    for (const auto& settings : allSettings) {
        for (const char button : { 'F', 'N', 'B', 'E', 'X' }) {
            for (int column = 8; column < 24; ++column) {
                CAPTURE( settings.blockSize, settings.bpm, button, column );
                const double pressTime = (column + 0.5) / 2.0;
                Session still { beat, settings };
                still.press('S');
                still.playUntil(pressTime);
                still.press(button);
                still.playUntil(35.75);

                Session moving { beat, settings };
                RestlessHand hand;
                moving.press('S');
                hand.playUntil(moving, pressTime);
                moving.press(button);
                hand.playUntil(moving, 35.75);

                REQUIRE( onTheGrid(moving) == onTheGrid(still) );
                REQUIRE( batteur_get_status(moving.player()) == batteur_get_status(still.player()) );
                REQUIRE( batteur_get_part_index(moving.player()) == batteur_get_part_index(still.player()) );
            }
        }
    }
}

TEST_CASE("[Feel] A fill replaces the hits that a loose drummer is about to play early")
{
    // B is on an offbeat, which moves a lot, and the first hit of the fill is there
    const auto beat = Beat().part("A..B..C.").fill("...1..2.");
    for (int bar = 1; bar < 40; ++bar) {
        CAPTURE( bar );
        Session session { beat, { 16 } };
        setFeel(session, { 0.0f, 0.0f, -1.0f });
        session.press('S');
        session.playUntil(bar * 4.0 + 0.5);
        session.press('F');
        session.playUntil(bar * 4.0 + 3.75);
        CHECK( countHits(session) == std::map<char, int> { { 'A', bar + 1 }, { 'B', bar }, { 'C', bar }, { '1', 1 }, { '2', 1 } } );
    }
}

TEST_CASE("[Feel] A hit played early right before a fill is back after it")
{
    // The fill joins in right away, before the place of the hit in the loop
    const auto beat = Beat().part("A..B..C.").fill("1.....2.");
    int earlyBars { 0 };
    for (int bar = 1; bar < 40; ++bar) {
        CAPTURE( bar );
        Session session { beat, { 16 } };
        setFeel(session, { 0.0f, 0.0f, -1.0f });
        session.press('S');
        session.playUntil(bar * 4.0 + 1.495);
        if (countHits(session)['B'] == bar)
            continue; // Late, or too close to its place

        ++earlyBars;
        session.press('F');
        session.playUntil(bar * 4.0 + 7.75);
        CHECK( countHits(session) == std::map<char, int> { { 'A', bar + 2 }, { 'B', bar + 2 }, { 'C', bar + 1 }, { '2', 1 } } );
    }
    CHECK( earlyBars > 5 );
}

TEST_CASE("[Feel] The same positions play the same notes, whatever the size of the audio blocks")
{
    const auto beat = Beat().part(rock()).fill("..&&&&$$").ending("1.......");
    const Feel feels[] { { 1.0f, 0.5f, -1.0f }, { -0.3f, -1.0f, -0.4f }, { 0.6f, 1.0f, 1.0f }, { 0.0f, 0.0f, -1.0f } };
    for (const auto& feel : feels) {
        CAPTURE( feel.busyness, feel.intensity, feel.tightness );
        const auto perform = [&](int blockSize) {
            Session session { beat, { blockSize } };
            setFeel(session, feel);
            session.press('S');
            session.playUntil(9.25);
            session.press('F');
            session.playUntil(17.25);
            session.press('E');
            session.playUntil(30.0);
            auto hits = session.hits();
            // The order of the hits of a same sample does not matter
            std::sort(hits.begin(), hits.end(), [](const auto& lhs, const auto& rhs) {
                return lhs.sample != rhs.sample ? lhs.sample < rhs.sample : lhs.note < rhs.note;
            });
            return hits;
        };
        const auto expected = perform(256);
        REQUIRE( expected.size() > 40 );
        for (const int blockSize : { 16, 64, 1000, 1 << 20 }) {
            CAPTURE( blockSize );
            const auto hits = perform(blockSize);
            REQUIRE( hits.size() == expected.size() );
            for (size_t i = 0; i < hits.size(); ++i) {
                CAPTURE( i, expected[i].note, expected[i].time, hits[i].time );
                CHECK( hits[i].note == expected[i].note );
                CHECK( std::abs(hits[i].sample - expected[i].sample) <= 1 );
                CHECK( hits[i].velocity == expected[i].velocity );
            }
        }
    }
}

TEST_CASE("[Feel] Nothing starts after the player has stopped, and what sounds is released")
{
    // A is right before the bar line, which a loose drummer often goes past
    const Beat beats[] {
        Beat().part(Pattern { { 0.0, '$' }, { 2.0, '&', 0.8f, 3.0 }, { 3.99, 'A' } }),
        Beat().part("$.&.$.&.").ending(Pattern { { 0.0, '$' }, { 2.0, '&', 0.8f, 3.0 }, { 3.99, 'A' } }),
    };
    for (const auto& beat : beats) {
        const bool hasEnding = &beat != &beats[0];
        for (const int blockSize : { 64, 1000 }) {
            for (int bar = 1; bar < 30; ++bar) {
                CAPTURE( hasEnding, blockSize, bar );
                Session session { beat, { blockSize } };
                setFeel(session, { 0.0f, 0.0f, bar % 2 == 0 ? -0.5f : -1.0f });
                session.press('S');
                session.playUntil(bar * 4.0 - 0.5);
                session.press('E');
                const double end = (hasEnding ? bar + 1 : bar) * 4.0;
                session.playUntil(end + 0.1);
                REQUIRE( batteur_get_status(session.player()) == BATTEUR_STOPPED );
                session.playUntil(end + 8.0);

                const auto hits = session.hits();
                CHECK( hits.back().time < end + 1e-4 );
                std::map<char, int> held;
                for (const auto& event : session.events())
                    held[event.note] += event.velocity > 0.0f ? 1 : -1;

                for (const auto& [note, count] : held)
                    CHECK( count == 0 );

                // The snare keeps its length
                CHECK( std::any_of(session.events().begin(), session.events().end(), [&](const auto& event) {
                    return event.note == '&' && event.velocity == 0.0f && event.time > end + 0.5;
                }) );
                // A late last hit is played right at the end, rather than lost
                CHECK( countHits(session)['A'] == (hasEnding ? 1 : bar) );
            }
        }
    }
}

TEST_CASE("[Feel] A fill that starts within a bar is the same whatever the size of the audio blocks")
{
    const Beat beats[] {
        Beat().part(rock()).fill("...12.34"),
        Beat().part(rock()).fill(wholeBars("...12.34")),
        Beat().part(rock()).fill("12345678"),
    };
    for (const auto& beat : beats) {
        // Each of a few bars, as a loose fill is not the same twice
        for (int column = 0; column < 24; ++column) {
            for (const float tightness : { -1.0f, -0.25f, 1.0f }) {
                const auto perform = [&](int blockSize) {
                    Session session { beat, { blockSize } };
                    setFeel(session, { 0.0f, 0.0f, tightness });
                    session.press('S');
                    session.playUntil(column * 0.5 + 0.2);
                    session.press('F');
                    session.playUntil(column * 0.5 + 6.0);
                    auto hits = session.hits();
                    std::sort(hits.begin(), hits.end(), [](const auto& lhs, const auto& rhs) {
                        return lhs.sample != rhs.sample ? lhs.sample < rhs.sample : lhs.note < rhs.note;
                    });
                    return hits;
                };
                const auto expected = perform(64);
                for (const int blockSize : { 256, 512, 1024, 1 << 20 }) {
                    CAPTURE( &beat - beats, column, tightness, blockSize );
                    const auto hits = perform(blockSize);
                    REQUIRE( hits.size() == expected.size() );
                    for (size_t i = 0; i < hits.size(); ++i) {
                        CHECK( hits[i].note == expected[i].note );
                        CHECK( std::abs(hits[i].sample - expected[i].sample) <= 1 );
                    }
                }
            }
        }
    }
}

TEST_CASE("[Feel] The intensity also changes the fills and the ending")
{
    const auto beat = Beat().part(rock()).fill("abcd&&&&").ending("1...&...");
    const auto velocities = [&](float intensity) {
        Session session { beat };
        setFeel(session, { 0.0f, intensity });
        session.press('S');
        session.playUntil(0.25);
        session.press('F');
        session.playUntil(5.0);
        session.press('E');
        session.playUntil(20.0);
        std::vector<float> velocities;
        for (const auto& hit : session.hits())
            velocities.push_back(hit.velocity);

        return velocities;
    };
    const auto soft = velocities(-1.0f);
    const auto written = velocities(0.0f);
    const auto hard = velocities(1.0f);
    REQUIRE( soft.size() == written.size() );
    REQUIRE( hard.size() == written.size() );
    for (size_t i = 0; i < written.size(); ++i) {
        CHECK( soft[i] < written[i] );
        CHECK( hard[i] > written[i] );
    }
}

TEST_CASE("[Feel] The sliders stay in place when another beat is loaded")
{
    Session session { Beat().part("$.&.$.&.") };
    const Session other { Beat().part("********") };
    setFeel(session, { -1.0f, 0.4f, -0.2f });
    REQUIRE( batteur_load(session.player(), other.beat()) );
    CHECK( batteur_get_intensity(session.player()) == 0.4f );
    CHECK( batteur_get_tightness(session.player()) == -0.2f );
    session.press('S');
    session.playUntil(3.75);
    CHECK( countHits(session) == std::map<char, int> { { '*', 4 } } );
}

TEST_CASE("[Feel] The bundled beats go through all the buttons while the sliders move")
{
    const std::string buttons { "FNBFNFE" };
    const auto perform = [&](Session& session, auto&& playUntil) {
        const double bar = session.quartersPerBar();
        double time { 0.0 };
        session.press('S');
        for (const char button : buttons) {
            time += 4.3 * bar;
            playUntil(time);
            session.press(button);
        }
        // A loop goes on up to its end when there is no ending
        playUntil(time + 40.0 * bar);
        return batteur_get_status(session.player()) == BATTEUR_STOPPED;
    };
    for (const auto& json : bundledBeats()) {
        Session still { json };
        CAPTURE( batteur_get_beat_name(still.beat()) );
        REQUIRE( perform(still, [&](double time) { still.playUntil(time); }) );

        // The same hits, except for a few that fall close to one of the same drum
        Session moving { json };
        RestlessHand hand;
        REQUIRE( perform(moving, [&](double time) { hand.playUntil(moving, time); }) );
        const auto expected = countHits(still);
        const auto counts = countHits(moving);
        REQUIRE( counts.size() == expected.size() );
        for (const auto& [note, count] : expected) {
            CAPTURE( static_cast<int>(note), count );
            CHECK( std::abs(counts.at(note) - count) <= 2 );
        }

        // With the busyness too, every hit is released in the end
        Session busy { json };
        RestlessHand busyHand { true };
        REQUIRE( perform(busy, [&](double time) { busyHand.playUntil(busy, time); }) );
        std::map<char, bool> isHeld;
        for (const auto& event : busy.events())
            isHeld[event.note] = event.velocity > 0.0f;

        CHECK( std::none_of(isHeld.begin(), isHeld.end(), [](const auto& drum) { return drum.second; }) );
    }
}
