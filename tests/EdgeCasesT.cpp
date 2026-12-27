// The finer points of how batteur plays, through the C API. See Timeline.h for how
// to read the drawings, and BehaviorT.cpp for the behavior in the usual cases.
#include "Timeline.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <cmath>
#include <vector>

using namespace batteur_test;
using Times = std::vector<double>;

namespace {

/// Asks for something at a precise time, and plays `quarters` quarters in all
Session pressAt(const Beat& beat, double time, char button, double quarters, Settings settings = {})
{
    Session session { beat, settings };
    session.press('S');
    session.playUntil(time);
    session.press(button);
    session.playUntil(quarters);
    return session;
}

/// Quarters are not a whole number of samples: a time can fall between two of them
const Settings unevenSamples { 256, 44100.0, 97.3 };

std::vector<float> velocitiesOf(const Session& session, char note)
{
    std::vector<float> velocities;
    for (const auto& event : session.events())
        if (event.note == note)
            velocities.push_back(event.velocity);

    return velocities;
}

}

TEST_CASE("[Loop] A last hit right on a bar line does not start another bar")
{
    // It is taken for the first beat of the next pass, as for the last hit of a fill
    CHECK( play(Beat().part("A.B.C.D.|E......."), "S.......|........|........")
        == together(                              "A.B.C.D.|A.B.C.D.|A.B.C.D.",
                                                  "........|E.......|E.......") );
    // An explicit length makes it a bar of its own
    CHECK( play(Beat().part(wholeBars("A.B.C.D.|E.......")), "S.......|........|........")
                                                          == "A.B.C.D.|E.......|A.B.C.D." );
}

TEST_CASE("[When] A press is late in the last 0.7 quarter of the bar")
{
    // The fill has a hit after the limit, to tell both cases apart
    const auto fill = GENERATE(Pattern("1.2.3.45"), wholeBars("1.2.3.45"));
    const auto settings = GENERATE(Settings {}, unevenSamples);
    const auto beat = Beat().part("A.B.C.D.").fill(fill);

    const auto early = pressAt(beat, 3.29, 'F', 7.75, settings);
    CHECK( early.timesOf('5') == Times { 3.5 } );
    CHECK( early.timesOf('1').empty() );

    const auto late = pressAt(beat, 3.31, 'F', 7.75, settings);
    CHECK( late.timesOf('1') == Times { 4.0 } );
    CHECK( late.timesOf('5') == Times { 7.5 } );
}

TEST_CASE("[When] A fill asked for right on a beat plays that beat")
{
    const auto fill = GENERATE(Pattern("1.2.3.4."), wholeBars("1.2.3.4."));
    const auto session = pressAt(Beat().part("A.B.C.D.").fill(fill), 2.0, 'F', 3.75);
    CHECK( session.timesOf('C').empty() );
    CHECK( session.timesOf('3') == Times { 2.0 } );
    CHECK( session.timesOf('4') == Times { 3.0 } );
}

TEST_CASE("[When] An ending asked for right on a bar line starts at once")
{
    const auto ending = GENERATE(Pattern("1.2.3.4."), wholeBars("1.2.3.4."));
    const auto session = pressAt(Beat().part("A.B.C.D.").ending(ending), 4.0, 'E', 12.0);
    CHECK( session.timesOf('1') == Times { 4.0 } );
    CHECK( session.timesOf('B') == Times { 1.0 } );
}

TEST_CASE("[When] A beat without an ending stops at once when asked right on a bar line")
{
    const auto session = pressAt(Beat().part("A.B.C.D.|E.F.G.H."), 4.0, 'E', 12.0);
    CHECK( session.timesOf('D') == Times { 3.0 } );
    CHECK( session.timesOf('E').empty() );
    CHECK( batteur_get_status(session.player()) == BATTEUR_STOPPED );
}

TEST_CASE("[When] Buttons pressed along with start are taken in order")
{
    Session session { Beat().part("A.B.C.D.").fill("1.2.3.4.").part("a.b.c.d.") };
    session.press('F'); // Too early
    session.press('S');
    session.press('N');
    session.playUntil(5.75);
    CHECK( session.timesOf('1').empty() );
    // Asked for right on a bar line, the next part starts at once
    CHECK( session.timesOf('A').empty() );
    CHECK( session.timesOf('a') == Times { 0.0, 4.0 } );
}

TEST_CASE("[When] Right after a bar line, even by less than a sample, a press belongs to the new bar")
{
    // The bar line is 0.02 samples before the end of a block: its hit has been played
    const auto beat = Beat().part("A.B.C.D.|E.F.G.H.").part("a.b.c.d.");
    const auto next = pressAt(beat, 4.0, 'N', 8.5, unevenSamples);
    CHECK( next.timesOf('H') == Times { 7.0 } );
    CHECK( next.timesOf('a') == Times { 8.0 } );

    const auto stop = pressAt(beat, 4.0, 'E', 12.0, unevenSamples);
    CHECK( stop.timesOf('H') == Times { 7.0 } );
    CHECK( stop.timesOf('A') == Times { 0.0 } );

    const auto ending = pressAt(Beat(beat).ending(wholeBars("1.2.3.4.")), 4.0, 'E', 12.0, unevenSamples);
    CHECK( ending.timesOf('E') == Times { 4.0 } );
    CHECK( ending.timesOf('1') == Times { 8.0 } );
}

TEST_CASE("[When] Nothing changes until the next block")
{
    Session session { Beat().part("A.B.C.D.") };
    session.press('S');
    CHECK( batteur_get_status(session.player()) == BATTEUR_STOPPED );
    session.playUntil(0.1);
    CHECK( batteur_get_status(session.player()) == BATTEUR_PLAYING );
}

TEST_CASE("[When] The transition replaces a fill waiting for the next bar")
{
    Session session { Beat().part("A.B.C.D.").fill("1.2.3.4.").transition("5.6.7.8.").part("a.b.c.d.") };
    session.press('S');
    session.playUntil(3.6);
    session.press('F');
    session.playUntil(3.8);
    session.press('N');
    session.playUntil(8.5);
    CHECK( session.timesOf('1').empty() );
    CHECK( session.timesOf('5') == Times { 4.0 } );
    CHECK( session.timesOf('a') == Times { 8.0 } );
}

TEST_CASE("[When] The next part starts at once when asked for right on a bar line")
{
    const auto session = pressAt(Beat().part("A.B.C.D.").part("a.b.c.d."), 4.0, 'N', 4.5);
    CHECK( session.timesOf('A') == Times { 0.0 } );
    CHECK( session.timesOf('a') == Times { 4.0 } );
}

TEST_CASE("[When] Mashing a button is the same as pressing it once")
{
    Session session { Beat().part("A.B.C.D.").fill("1.2.3.4.").fill("5.6.7.8.") };
    session.press('S');
    session.playUntil(0.5);
    for (int i = 0; i < 1000; ++i)
        session.press('F');

    session.playUntil(5.75);
    CHECK( session.timesOf('2') == Times { 1.0 } );
    CHECK( session.timesOf('6').empty() );
    CHECK( session.timesOf('A') == Times { 0.0, 4.0 } );
}

TEST_CASE("[Fill] A fill has nothing to play between its last hit and the last 0.7 quarter")
{
    // Nothing is changed to the main loop, but it counts as playing the first fill
    const auto fill = GENERATE(Pattern("1.2.3.4."), wholeBars("1.2.3.4."));
    CHECK( play(Beat().part("A.B.C.D.").fill(fill).fill("5.6.7.8."), "S.....F.|..F.....")
                                                                  == "A.B.C.D.|A.B.7.8." );
}

TEST_CASE("[Fill] A pickup before the bar of the fill is only heard when asked for late")
{
    const auto beat = Beat().part("AaBbCcDd").fill(".......1|2.3.4.5.");
    CHECK( play(beat, "S.F.....|........")
                   == "AaB.4.5.|AaBbCcDd" ); // Skipped, to join in right away
    CHECK( play(beat, "S......F|........|........")
                   == "AaBbCcDd|2.3.4.5.|AaBbCcDd" ); // Just missed

    const auto inTime = pressAt(beat, 3.4, 'F', 7.75);
    CHECK( inTime.timesOf('1') == Times { 3.5 } );
    CHECK( inTime.timesOf('2') == Times { 4.0 } );
}

TEST_CASE("[Fill] With an explicit length, a pickup is always heard")
{
    const auto beat = Beat().part("AaBbCcDd").fill(wholeBars(".......1|2.3.4.5."));
    CHECK( play(beat, "S.F.....|........|........")
                   == "AaBbCcD1|2.3.4.5.|AaBbCcDd" );
    CHECK( play(beat, "S......F|........|........|........")
                   == "AaBbCcDd|AaBbCcD1|2.3.4.5.|AaBbCcDd" );
}

TEST_CASE("[Fill] A fill that is only a pickup is played at its place")
{
    const auto fill = GENERATE(Pattern(".......1"), wholeBars(".......1"));
    CHECK( play(Beat().part("AaBbCcDd").fill(fill), "S.F.....|........")
                                                 == "AaBbCcD1|AaBbCcDd" );
}

TEST_CASE("[Fill] A fill that is only a pickup waits for the next bar if just missed")
{
    const auto fill = GENERATE(Pattern(".......1"), wholeBars(".......1"));
    CHECK( play(Beat().part("AaBbCcDd").fill(fill), "S......F|........")
                                                 == "AaBbCcDd|AaBbCcD1" );
}

TEST_CASE("[Fill] Asked for in the middle of a pickup, the rest of it is played at once")
{
    const auto beat = Beat().part("A.B.C.D.").fill({ { 3.5, '1' }, { 3.75, '2' } });
    const auto session = pressAt(beat, 3.55, 'F', 8.5);
    CHECK( session.timesOf('1').empty() );
    CHECK( session.timesOf('2') == Times { 3.75 } );
}

TEST_CASE("[Fill] A first hit slightly after the bar line is played there, whatever the sequence")
{
    const char button = GENERATE('F', 'N', 'B', 'E');
    CAPTURE( button );
    const auto beatWith = [](const Pattern& pattern) {
        return Beat().part("A.B.C.D.").fill(pattern).transition(pattern).breakFill(pattern).ending(pattern);
    };
    Pattern late { { 0.01, '1' }, { 1.0, '2' } };
    // The main loop goes on up to there, so its own first beat is heard as well
    const auto session = pressAt(beatWith(late), 3.5, button, 7.5);
    CHECK( session.timesOf('A') == Times { 0.0, 4.0 } );
    CHECK( session.timesOf('1') == Times { 4.01 } );
    CHECK( session.timesOf('B') == Times { 1.0 } );

    // With an explicit length, it is replaced
    late.bars = 1;
    const auto explicitLength = pressAt(beatWith(late), 3.5, button, 7.5);
    CHECK( explicitLength.timesOf('A') == Times { 0.0 } );
    CHECK( explicitLength.timesOf('1') == Times { 4.01 } );
}

TEST_CASE("[Fill] With an explicit length, a fill starts on the bar line or right before its first hit")
{
    // A first hit in the first quarter of a beat does not count as a late start
    const auto beatWith = [](double firstHit) {
        Pattern fill { { firstHit, '1' } };
        fill.bars = 1;
        return Beat().part({ { 0.0, 'A' }, { 0.2, 'a' }, { 0.4, 'B' }, { 0.47, 'b' } }).fill(fill);
    };
    CHECK( pressAt(beatWith(0.24), 3.5, 'F', 7.5).timesOf('A') == Times { 0.0 } );

    // The main loop stops 0.05 quarter before the hit
    const auto session = pressAt(beatWith(0.5), 3.5, 'F', 7.5);
    CHECK( session.timesOf('B') == Times { 0.4, 4.4 } );
    CHECK( session.timesOf('b') == Times { 0.47 } );
    CHECK( session.timesOf('1') == Times { 4.5 } );
}

TEST_CASE("[Fill] A silent bar at the start of a fill is left out")
{
    const auto fill = GENERATE(Pattern("........|1.2.3.4."), wholeBars("........|1.2.3.4."));
    const auto beat = Beat().part("A.B.C.D.").fill(fill);
    CHECK( play(beat, "S.F.....|........")
                   == "A.B.3.4.|A.B.C.D." );
    CHECK( play(beat, "S......F|........|........")
                   == "A.B.C.D.|1.2.3.4.|A.B.C.D." );
}

TEST_CASE("[Fill] The main loop goes on up to the first hit after a silent bar")
{
    const auto fill = GENERATE(Pattern("........|....3.4."), wholeBars("........|....3.4."));
    const auto beat = Beat().part("A.B.C.D.").fill(fill);
    CHECK( play(beat, "SF......|........")
                   == "A.B.3.4.|A.B.C.D." );
    CHECK( play(beat, "S......F|........|........")
                   == "A.B.C.D.|A.B.3.4.|A.B.C.D." );
}

TEST_CASE("[Fill] A last hit slightly after the bar line replaces the first of the main loop")
{
    const auto beat = Beat().part("A.B.C.D.").fill({ { 2.0, '3' }, { 3.0, '4' }, { 4.01, '5' } });
    const auto session = pressAt(beat, 1.5, 'F', 8.75);
    CHECK( session.timesOf('5') == Times { 4.01 } );
    CHECK( session.timesOf('A') == Times { 0.0, 8.0 } );
    CHECK( session.timesOf('B') == Times { 1.0, 5.0 } );
}

TEST_CASE("[Fill] A last hit too late to be on the bar line starts another bar")
{
    const auto beat = Beat().part("A.B.C.D.").fill({ { 2.0, '3' }, { 3.0, '4' }, { 4.1, '5' } });
    const auto session = pressAt(beat, 1.5, 'F', 8.75);
    CHECK( session.timesOf('5') == Times { 4.1 } );
    CHECK( session.timesOf('A') == Times { 0.0, 8.0 } );
    CHECK( session.timesOf('B') == Times { 1.0 } );
}

TEST_CASE("[Fill] A last hit further into the next bar makes the fill last until its end")
{
    CHECK( play(Beat().part("A.B.C.D.").fill("1.2.3.4.|.5......"), "S......F|........|........|........")
                                                                == "A.B.C.D.|1.2.3.4.|.5......|A.B.C.D." );
}

TEST_CASE("[Ending] The last hit of a fill on the bar line is played before a late ending too")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.|5.......").ending("....y.z.");
    CHECK( play(beat, "SF.....E|........|........")
        == together(  "A.2.3.4.|A.B.y.z.|........",
                      "........|5.......|........") );

    // Slightly late, it replaces the first hit of the main loop
    const auto late = Beat().part("A.B.C.D.").fill({ { 3.0, '4' }, { 4.01, '5' } }).ending("....y.z.");
    Session session { late };
    session.press('S');
    session.playUntil(2.5);
    session.press('F');
    session.playUntil(3.5);
    session.press('E');
    session.playUntil(9.0);
    CHECK( session.timesOf('5') == Times { 4.01 } );
    CHECK( session.timesOf('A') == Times { 0.0 } );
    CHECK( session.timesOf('B') == Times { 1.0, 5.0 } );
    CHECK( session.timesOf('y') == Times { 6.0 } );
}

TEST_CASE("[Merge] The same hit in two sequences following each other is played once")
{
    // How close hits must be depends on the tempo
    const auto settings = GENERATE(Settings {}, Settings { 256, 48000.0, 30.0 });
    SECTION("Right at the same time")
    {
        CHECK( play(Beat().part("A.B.C.D.").fill("1.2.3.4.|A......."), "S.F.....|........")
                                                                    == "A.B.3.4.|A.B.C.D." );
    }

    SECTION("Slightly apart, when a loop starts again")
    {
        Session session { Beat().part({ { 0.0, 'A' }, { 2.0, 'A' }, { 3.97, 'A' } }), settings };
        session.press('S');
        session.playUntil(5.0);
        CHECK( session.timesOf('A') == Times { 0.0, 2.0, 3.97 } );
    }
}

TEST_CASE("[Merge] A clearly louder hit is an accent, and always played")
{
    // How close hits must be depends on the tempo
    const auto settings = GENERATE(Settings {}, Settings { 256, 48000.0, 30.0 });
    Session session { Beat().part({ { 0.0, 'A', 1.0f, 0.1 }, { 3.97, 'A', 0.3f, 0.02 } }), settings };
    session.press('S');
    session.playUntil(5.0);
    CHECK( session.timesOf('A') == Times { 0.0, 3.97, 4.0 } );
}

TEST_CASE("[Merge] Within a sequence, only hits that sound as one are merged")
{
    // How close hits must be depends on the tempo
    const auto settings = GENERATE(Settings {}, Settings { 256, 48000.0, 30.0 });
    SECTION("A hundredth of a quarter apart")
    {
        Session session { Beat().part({ { 0.0, 'A' }, { 0.01, 'A' }, { 2.0, 'A' } }), settings };
        session.press('S');
        session.playUntil(3.0);
        CHECK( session.timesOf('A') == Times { 0.0, 2.0 } );
    }

    SECTION("Hits as close as the ones of a flam are both played")
    {
        Session session { Beat().part({ { 0.97, 'A', 0.8f, 0.02 }, { 1.0, 'A', 0.8f, 0.5 } }), settings };
        session.press('S');
        session.playUntil(3.0);
        CHECK( session.timesOf('A') == Times { 0.97, 1.0 } );
    }

    SECTION("A flam is played, and the grace note released before the main hit")
    {
        Session session { Beat().part({ { 0.97, 'A', 0.3f, 0.03 }, { 1.0, 'A', 1.0f, 0.5 } }), settings };
        session.press('S');
        session.playUntil(3.0);
        CHECK( session.timesOf('A') == Times { 0.97, 1.0 } );
        CHECK( velocitiesOf(session, 'A') == std::vector<float> { 0.3f, 0.0f, 1.0f, 0.0f } );
    }
}

TEST_CASE("[Release] The last hit of an ending is released after the player stops")
{
    const auto session = pressAt(Beat().part("A.B.C.D.").ending({ { 3.5, '1', 0.8f, 2.0 } }), 1.5, 'E', 8.0);
    CHECK( batteur_get_status(session.player()) == BATTEUR_STOPPED );
    CHECK( velocitiesOf(session, '1') == std::vector<float> { 0.8f, 0.0f } );
}

TEST_CASE("[Release] All off forgets the hits being held")
{
    // The host is expected to silence them, as the LV2 plug-in does
    const auto session = pressAt(Beat().part({ { 0.0, 'A', 0.8f, 2.0 } }), 1.0, 'X', 8.0);
    CHECK( velocitiesOf(session, 'A') == std::vector<float> { 0.8f } );
}

TEST_CASE("[Velocity] Velocities are kept between 0 and 1")
{
    Session session { Beat().part({ { 0.0, 'A', 2.0f }, { 1.0, 'B', -1.0f } }) };
    session.press('S');
    session.playUntil(2.0);
    CHECK( velocitiesOf(session, 'A') == std::vector<float> { 1.0f, 0.0f } );
    CHECK( velocitiesOf(session, 'B') == std::vector<float> { 0.0f, 0.0f } );
}

TEST_CASE("[Tempo] The tempo can change while playing")
{
    Session session { Beat().part("A.B.C.D.") };
    session.press('S');
    session.playUntil(1.5);
    batteur_set_tempo(session.player(), 60.0); // Half of the initial one
    session.playUntil(6.0);
    // Times are still in quarters of the initial tempo, half as long as the new ones
    CHECK( session.timesOf('B') == Times { 1.0 } );
    CHECK( session.timesOf('C') == Times { 2.5 } );
    CHECK( session.timesOf('D') == Times { 4.5 } );
}

TEST_CASE("[Reset] Loading a beat starts afresh, with its tempo")
{
    Session session { Beat().part("A.B.C.D.").part({ { 0.0, 'E', 0.8f, 3.0 } }).fill("1.2.3.4.").fill("5.6.7.8.") };
    Session other { Beat().tempo(90.0).part("a.b.c.d.") };
    session.press('S');
    session.press('N');
    session.playUntil(0.25);
    session.press('F');
    session.playUntil(4.5); // Back in the main loop
    REQUIRE( batteur_get_part_index(session.player()) == 1 );
    REQUIRE( batteur_get_fill_index(session.player()) == 1 );

    REQUIRE( batteur_load(session.player(), other.beat()) );
    CHECK( batteur_get_tempo(session.player()) == 90.0 );
    CHECK( batteur_get_status(session.player()) == BATTEUR_STOPPED );
    CHECK( batteur_get_part_index(session.player()) == 0 );
    CHECK( batteur_get_fill_index(session.player()) == 0 );

    session.playUntil(8.0);
    session.press('S');
    session.playUntil(9.0);
    CHECK( session.timesOf('a') == Times { 8.0 } );
    // The hit being held is forgotten
    CHECK( velocitiesOf(session, 'E') == std::vector<float> { 0.8f, 0.0f, 0.8f } );
}

TEST_CASE("[Reset] All off goes back to the first part and the first fill")
{
    const auto beat = Beat()
        .part("A.B.C.D.").fill("1.2.3.4.").fill("5.6.7.8.")
        .part("a.b.c.d.").fill("i.j.k.l.").fill("m.n.o.p.");
    CHECK( play(beat, "S.N.....|F...X...|S.F.....")
                   == "A.B.C.D.|a.j.k...|A.B.3.4." );

    Session session { beat };
    playOnce(session, "S.N.....|F...X...");
    CHECK( !batteur_playing(session.player()) );
    CHECK( batteur_get_part_index(session.player()) == 0 );
    CHECK( batteur_get_fill_index(session.player()) == 0 );
    CHECK( batteur_get_bar_position(session.player()) == 0.0 );
}

TEST_CASE("[Reset] The player is playing from start to the end of the ending")
{
    Session session { Beat().intro("1.......").part("A.......").fill("2.......").transition("3.......")
        .ending(wholeBars("4.......")) };
    const auto playing = [&] { return batteur_playing(session.player()); };
    CHECK( !playing() );
    session.press('S');
    for (double time = 0.5; time < 16.0; time += 0.5) {
        session.playUntil(time);
        CHECK( playing() );
        if (time == 4.5)
            session.press('F');
        else if (time == 8.5)
            session.press('N');
        else if (time == 11.5)
            session.press('E');
    }
    session.playUntil(16.5);
    CHECK( !playing() );
}

TEST_CASE("[Position] The position in the bar is counted in beats")
{
    Session session { Beat().part("A.B.C.D.|E.F.G.H.") };
    CHECK( batteur_get_bar_position(session.player()) == 0.0 );
    session.press('S');
    for (double time : { 0.5, 1.75, 3.9, 4.5, 7.25, 8.5 }) {
        session.playUntil(time);
        CHECK( std::abs(batteur_get_bar_position(session.player()) - std::fmod(time, 4.0)) < 1e-3 );
    }
}

TEST_CASE("[Position] The beats are the ones of the time signature")
{
    // One quarter into a bar of 6/8 is two beats
    Session session { Beat().meter(6, 8).part("ABCDEF") };
    session.press('S');
    session.playUntil(1.0);
    CHECK( std::abs(batteur_get_bar_position(session.player()) - 2.0) < 1e-3 );
}

TEST_CASE("[Position] The part number is the one asked for, even before it is heard")
{
    Session session { Beat().part("A.B.C.D.").part("a.b.c.d.") };
    session.press('S');
    session.playUntil(0.5);
    CHECK( batteur_get_part_index(session.player()) == 0 );
    session.press('N');
    session.playUntil(0.6);
    CHECK( batteur_get_part_index(session.player()) == 1 );
}

TEST_CASE("[Position] The fill number is the one that plays, or the next one outside of a fill")
{
    Session session { Beat().part("A.B.C.D.").fill("1.2.3.4.").fill("5.6.7.8.").part("a.b.c.d.").breakFill("w.x.y.z.") };
    const auto fillDuring = [&](char button, double time) {
        session.playUntil(time);
        session.press(button);
        session.playUntil(time + 0.1);
        return batteur_get_fill_index(session.player());
    };
    const auto fillAt = [&](double time) {
        session.playUntil(time);
        return batteur_get_fill_index(session.player());
    };
    session.press('S');
    CHECK( fillAt(0.25) == 0 );
    CHECK( fillDuring('F', 0.5) == 0 );
    CHECK( fillAt(4.25) == 1 );
    CHECK( fillDuring('B', 4.5) == 1 ); // Leaves the fills alone
    CHECK( fillAt(8.25) == 1 );
    CHECK( fillDuring('F', 8.5) == 1 );
    CHECK( fillAt(12.25) == 0 ); // Back to the first one
    CHECK( fillDuring('F', 12.5) == 0 );
    CHECK( fillAt(16.25) == 1 );
    CHECK( fillDuring('N', 16.5) == 0 ); // Of the next part
}

TEST_CASE("[Meter] Bars can last a fractional number of quarters")
{
    Session session { Beat().meter(5, 3)
        .intro([] { auto intro = Pattern { { 0.0, '1' } }; intro.bars = 3; return intro; }())
        .part({ { 0.0, 'A' }, { 2.0, 'B' } }) };
    session.press('S');
    session.playUntil(30.0);
    // Bars of 20/3 quarters
    CHECK( session.timesOf('1') == Times { 0.0 } );
    CHECK( session.timesOf('A') == Times { 20.0, 26.667 } );
    CHECK( session.timesOf('B') == Times { 22.0, 28.667 } );
}
