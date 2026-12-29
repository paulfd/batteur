// What batteur promises to someone pressing its buttons, through the C API.
// See Timeline.h for how to read the drawings, and EdgeCasesT.cpp for the
// finer points.
#include "Timeline.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <algorithm>
#include <cmath>
#include <string>

using namespace batteur_test;

TEST_CASE("[Loop] The main loop plays over and over")
{
    CHECK( play(Beat().part("A.B.C.D."), "S.......|........|........")
                                      == "A.B.C.D.|A.B.C.D.|A.B.C.D." );
}

TEST_CASE("[Loop] A loop can last several bars")
{
    CHECK( play(Beat().part("A.B.C.D.|E.F.G.H."), "S.......|........|........|........")
                                               == "A.B.C.D.|E.F.G.H.|A.B.C.D.|E.F.G.H." );
}

TEST_CASE("[Loop] A loop lasts whole bars, even if it ends with silence")
{
    CHECK( play(Beat().part("A......."), "S.......|........|........")
                                      == "A.......|A.......|A......." );
    CHECK( play(Beat().part("A.B.....|..C....."), "S.......|........|........")
                                               == "A.B.....|..C.....|A.B....." );
}

TEST_CASE("[Loop] A loop with an explicit length can end with silent bars")
{
    CHECK( play(Beat().part(wholeBars("A.B.C.D.|........")), "S.......|........|........|........")
                                                          == "A.B.C.D.|........|A.B.C.D.|........" );
}

TEST_CASE("[Loop] Bars follow the time signature")
{
    CHECK( play(Beat().meter(3, 4).part("A.B.C."), "S.....|......|......")
                                                == "A.B.C.|A.B.C.|A.B.C." );
    CHECK( play(Beat().meter(6, 8).part("ABCDEF"), "S.....|......|......")
                                                == "ABCDEF|ABCDEF|ABCDEF" );
    CHECK( play(Beat().meter(7, 8).part("A.B.C.D"), "S......|.......|.......")
                                                 == "A.B.C.D|A.B.C.D|A.B.C.D" );
}

TEST_CASE("[Loop] Several drums can be hit at once, and played as flams")
{
    const auto groove = together("A.B.C.D.",
                                 "h.hhh.hh",
                                 "..~...~.");
    CHECK( play(Beat().part(groove), "S.......|........")
        == together(                 "A.B.C.D.|A.B.C.D.",
                                     "h.hhh.hh|h.hhh.hh",
                                     "..~...~.|..~...~.") );
}

TEST_CASE("[Loop] Every hit is released after its duration")
{
    Session session { Beat().part({ { 0.0, 'A', 0.8f, 0.25 }, { 1.0, 'B', 0.5f, 2.0 } }) };
    session.press('S');
    session.playUntil(3.5);

    const auto& events = session.events();
    REQUIRE( events.size() == 4 );
    CHECK( (events[0].note == 'A' && events[0].velocity == 0.8f) );
    CHECK( (events[1].note == 'A' && events[1].velocity == 0.0f) );
    CHECK( std::abs(events[1].time - 0.25) < 1e-4 );
    CHECK( (events[2].note == 'B' && events[2].velocity == 0.5f) );
    CHECK( (events[3].note == 'B' && events[3].velocity == 0.0f) );
    CHECK( std::abs(events[3].time - 3.0) < 1e-4 );
}

TEST_CASE("[Intro] The intro is played once, before the main loop")
{
    const auto beat = Beat().intro("1.2.3.4.").part("A.B.C.D.");
    CHECK( play(beat, "S.......|........|........")
                   == "1.2.3.4.|A.B.C.D.|A.B.C.D." );
    CHECK( statusDuring(beat, "S.......|........|........")
                           == "IIIIIIII|PPPPPPPP|PPPPPPPP" );
}

TEST_CASE("[Intro] The beat can be started without its intro")
{
    CHECK( play(Beat().intro("1.2.3.4.").part("A.B.C.D."), "s.......|........")
                                                        == "A.B.C.D.|A.B.C.D." );
}

TEST_CASE("[Intro] The last hit of an intro can fall on the first beat of the main loop")
{
    CHECK( play(Beat().intro("1.2.3.4.|5.......").part("A.B.C.D."), "S.......|........|........")
        == together(                                                "1.2.3.4.|A.B.C.D.|A.B.C.D.",
                                                                    "........|5.......|........") );
}

TEST_CASE("[Bars] With an explicit length, silent bars at the end are played in full")
{
    const auto silentEnd = wholeBars("1.2.3.4.|........");
    CHECK( play(Beat().intro(silentEnd).part("A.B.C.D."), "S.......|........|........")
                                                       == "1.2.3.4.|........|A.B.C.D." );
    CHECK( play(Beat().part("A.B.C.D.").fill(silentEnd), "S.F.....|........|........")
                                                      == "A.B.3.4.|........|A.B.C.D." );
    CHECK( play(Beat().part("A.B.C.D.").transition(silentEnd).part("a.b.c.d."), "S.N.....|........|........")
                                                                             == "A.B.3.4.|........|a.b.c.d." );
    CHECK( statusDuring(Beat().part("A.B.C.D.").ending(silentEnd), "S.E.....|........|........|........")
                                                                == "PPEEEEEE|EEEEEEEE|EEEEEEEE|--------" );
}

TEST_CASE("[Fill] Asked for early, a fill joins in at the current place in the bar")
{
    // With or without an explicit length
    const auto fill = GENERATE(Pattern("1.2.3.4."), wholeBars("1.2.3.4."));
    const auto beat = Beat().part("A.B.C.D.").fill(fill);
    CHECK( play(beat, "SF......|........")
                   == "A.2.3.4.|A.B.C.D." );
    CHECK( play(beat, "S.F.....|........")
                   == "A.B.3.4.|A.B.C.D." );
    CHECK( play(beat, "S...F...|........")
                   == "A.B.C.4.|A.B.C.D." );
}

TEST_CASE("[Fill] Asked for at the end of a bar, a fill plays in full over the next bar")
{
    const auto fill = GENERATE(Pattern("1.2.3.4."), wholeBars("1.2.3.4."));
    CHECK( play(Beat().part("A.B.C.D.").fill(fill), "S......F|........|........")
                                                 == "A.B.C.D.|1.2.3.4.|A.B.C.D." );
}

TEST_CASE("[Fill] The main loop goes on up to the first hit of the fill")
{
    const auto fill = GENERATE(Pattern("....3.4."), wholeBars("....3.4."));
    const auto beat = Beat().part("A.B.C.D.").fill(fill);
    CHECK( play(beat, "SF......|........|........")
                   == "A.B.3.4.|A.B.C.D.|A.B.C.D." );
    CHECK( play(beat, "S....F..|........|........")
                   == "A.B.C.4.|A.B.C.D.|A.B.C.D." );
    CHECK( play(beat, "S......F|........|........")
                   == "A.B.C.D.|A.B.3.4.|A.B.C.D." );
}

TEST_CASE("[Fill] After a fill, the main loop starts again from its first bar")
{
    const auto beat = Beat().part("A.B.C.D.|E.F.G.H.").fill("1.2.3.4.");
    CHECK( play(beat, "S.F.....|........|........")
                   == "A.B.3.4.|A.B.C.D.|E.F.G.H." );
    CHECK( play(beat, "S.......|..F.....|........|........")
                   == "A.B.C.D.|E.F.3.4.|A.B.C.D.|E.F.G.H." );
    CHECK( play(beat, "S......F|........|........|........")
                   == "A.B.C.D.|1.2.3.4.|A.B.C.D.|E.F.G.H." );
    // Waiting for the fill can take the loop back to its beginning
    CHECK( play(beat, "S.......|.......F|........|........")
                   == "A.B.C.D.|E.F.G.H.|1.2.3.4.|A.B.C.D." );
}

TEST_CASE("[Fill] Drums hit at once all switch together, and flams go through")
{
    // The bass drum k and the hi-hat h are in both the main loop and the fill
    const auto drawing = together("..2.3.4.",
                                  "....~...",
                                  "h.h.h.h.",
                                  "k.......");
    const auto fill = GENERATE_COPY(Pattern(drawing), wholeBars(drawing));
    const auto beat = Beat().part(together("A.B.C.D.",
                                           "h.h.h.h.",
                                           "k...k...")).fill(fill);
    CHECK( play(beat, "S.F.....|........")
        == together(  "A.B.3.4.|A.B.C.D.",
                      "....~...|........",
                      "h.h.h.h.|h.h.h.h.",
                      "k.......|k...k...") );
    CHECK( play(beat, "S......F|........|........")
        == together(  "A.B.C.D.|..2.3.4.|A.B.C.D.",
                      "........|....~...|........",
                      "h.h.h.h.|h.h.h.h.|h.h.h.h.",
                      "k...k...|k.......|k...k...") );
}

TEST_CASE("[Fill] A flam can open a fill")
{
    const auto drawing = together("....3.4.",
                                  "....~...");
    const auto fill = GENERATE_COPY(Pattern(drawing), wholeBars(drawing));
    CHECK( play(Beat().part("A.B.C.D.").fill(fill), "S......F|........|........")
        == together(                                "A.B.C.D.|A.B.3.4.|A.B.C.D.",
                                                    "........|....~...|........") );
}

TEST_CASE("[Fill] A flam can close a fill on the first beat of the main loop")
{
    const auto beat = Beat().part("A.B.C.D.").fill(together("....3.4.|5.......",
                                                            "........|~......."));
    CHECK( play(beat, "S.F.....|........")
        == together(  "A.B.3.4.|A.B.C.D.",
                      "........|5.......",
                      "........|~.......") );
    // The groove already has the drum that closes the fill
    CHECK( play(Beat().part("A.B.C.D.").fill(together("..2.3.4.|A.......",
                                                      "........|~.......")), "S.F.....|........|........")
        == together(                                                        "A.B.3.4.|A.B.C.D.|A.B.C.D.",
                                                                            "........|~.......|........") );
}

TEST_CASE("[Fill] A fill can last several bars")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.|5.6.7.8.");
    CHECK( play(beat, "S.F.....|........|........")
                   == "A.B.3.4.|5.6.7.8.|A.B.C.D." );
    CHECK( play(beat, "S......F|........|........|........")
                   == "A.B.C.D.|1.2.3.4.|5.6.7.8.|A.B.C.D." );
}

TEST_CASE("[Fill] The last hit of a fill can fall on the first beat of the main loop")
{
    CHECK( play(Beat().part("A.B.C.D.").fill("1.2.3.4.|5......."), "S.F.....|........|........")
        == together(                                               "A.B.3.4.|A.B.C.D.|A.B.C.D.",
                                                                   "........|5.......|........") );
    // An explicit length says otherwise: here, the fill has a second bar
    CHECK( play(Beat().part("A.B.C.D.").fill(wholeBars("1.2.3.4.|5.......")), "S.F.....|........|........")
                                                                           == "A.B.3.4.|5.......|A.B.C.D." );
}

TEST_CASE("[Fill] Each request plays the next fill of the part, then the first again")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.").fill("5.6.7.8.");
    CHECK( play(beat, "S.F.....|..F.....|..F.....|........")
                   == "A.B.3.4.|A.B.7.8.|A.B.3.4.|A.B.C.D." );
}

TEST_CASE("[Fill] Pressing again during a fill does nothing")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.").fill("5.6.7.8.");
    CHECK( play(beat, "SF.F.F.F|........|..F.....")
                   == "A.2.3.4.|A.B.C.D.|A.B.7.8." );
}

TEST_CASE("[Fill] The status goes from playing to fill as soon as the button is pressed")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.");
    CHECK( statusDuring(beat, "S.F.....|........")
                           == "PPFFFFFF|PPPPPPPP" );
    CHECK( statusDuring(beat, "S......F|........|........")
                           == "PPPPPPPF|FFFFFFFF|PPPPPPPP" );
}

TEST_CASE("[Break] A break plays like a fill, without using up the fills of the part")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.").fill("5.6.7.8.").breakFill("w.x.y.z.");
    CHECK( play(beat, "S.B.....|..F.....|..B.....|..F.....")
                   == "A.B.y.z.|A.B.3.4.|A.B.y.z.|A.B.7.8." );
    CHECK( play(beat, "S......B|........|........")
                   == "A.B.C.D.|w.x.y.z.|A.B.C.D." );
    CHECK( statusDuring(beat, "S.B.....|........")
                           == "PPFFFFFF|PPPPPPPP" );
}

TEST_CASE("[Next] The transition of the part leads to the next part")
{
    const auto transition = GENERATE(Pattern("1.2.3.4."), wholeBars("1.2.3.4."));
    const auto beat = Beat().part("A.B.C.D.").transition(transition).part("a.b.c.d.");
    CHECK( play(beat, "S.N.....|........|........")
                   == "A.B.3.4.|a.b.c.d.|a.b.c.d." );
    CHECK( play(beat, "S......N|........|........")
                   == "A.B.C.D.|1.2.3.4.|a.b.c.d." );
    CHECK( statusDuring(beat, "S......N|........|........")
                           == "PPPPPPPN|NNNNNNNN|PPPPPPPP" );
}

TEST_CASE("[Next] The last hit of a transition can fall on the first beat of the next part")
{
    CHECK( play(Beat().part("A.B.C.D.").transition("1.2.3.4.|5.......").part("a.b.c.d."), "S.N.....|........")
        == together(                                                                      "A.B.3.4.|a.b.c.d.",
                                                                                          "........|5.......") );
}

TEST_CASE("[Next] The main loop goes on up to the first hit of the transition")
{
    const auto transition = GENERATE(Pattern("....3.4."), wholeBars("....3.4."));
    CHECK( play(Beat().part("A.B.C.D.").transition(transition).part("a.b.c.d."),
                       "S......N|........|........")
                    == "A.B.C.D.|A.B.3.4.|a.b.c.d." );
}

TEST_CASE("[Next] Flams and drums hit at once go through transitions and endings")
{
    const auto drawing = together("1.2.3.4.",
                                  "h.h.h.h.",
                                  "..~...~.");
    const auto sequence = GENERATE_COPY(Pattern(drawing), wholeBars(drawing));
    const auto beat = Beat().part("A.B.C.D.").transition(sequence).part("a.b.c.d.").ending(sequence);
    CHECK( play(beat, "S......N|........|........")
        == together(  "A.B.C.D.|1.2.3.4.|a.b.c.d.",
                      "........|h.h.h.h.|........",
                      "........|..~...~.|........") );
    CHECK( play(beat, "S......E|........|........")
        == together(  "A.B.C.D.|1.2.3.4.|........",
                      "........|h.h.h.h.|........",
                      "........|..~...~.|........") );
}

TEST_CASE("[Next] Without a transition, the next part starts on the next bar")
{
    CHECK( play(Beat().part("A.B.C.D.").part("a.b.c.d."), "S.N.....|........|........")
                                                       == "A.B.C.D.|a.b.c.d.|a.b.c.d." );
    CHECK( play(Beat().part("A.B.C.D.").part("a.b.c.d."), "S......N|........|........")
                                                       == "A.B.C.D.|a.b.c.d.|a.b.c.d." );
    // Even in the middle of a longer loop
    CHECK( play(Beat().part("A.B.C.D.|E.F.G.H.").part("a.b.c.d."), "S.N.....|........|........")
                                                                == "A.B.C.D.|a.b.c.d.|a.b.c.d." );
}

TEST_CASE("[Next] The first part comes after the last one")
{
    CHECK( play(Beat().part("A.B.C.D.").part("a.b.c.d."), "S.N.....|..N.....|........")
                                                       == "A.B.C.D.|a.b.c.d.|A.B.C.D." );
    // A lone part follows itself
    CHECK( play(Beat().part("A.B.C.D.").transition("1.2.3.4."), "S.N.....|........")
                                                             == "A.B.3.4.|A.B.C.D." );
}

TEST_CASE("[Next] Each part has its own fills, starting from the first one")
{
    const auto beat = Beat()
        .part("A.B.C.D.").fill("1.2.3.4.").fill("5.6.7.8.")
        .part("a.b.c.d.").fill("w.x.y.z.");
    CHECK( play(beat, "S.F.....|..N.....|..F.....|..N.....|..F.....")
                   == "A.B.3.4.|A.B.C.D.|a.b.y.z.|a.b.c.d.|A.B.3.4." );
}

TEST_CASE("[Next] Asking for a fill or for another part while changing parts does nothing")
{
    const auto beat = Beat().part("A.B.C.D.").fill("5.6.7.8.").transition("1.2.3.4.").part("a.b.c.d.");
    CHECK( play(beat, "SN.F.N.F|........|........")
                   == "A.2.3.4.|a.b.c.d.|a.b.c.d." );
}

TEST_CASE("[Next] The transition replaces a fill that has not started yet")
{
    const auto beat = Beat().part("A.B.C.D.").fill("....3.4.").transition("....7.8.").part("a.b.c.d.");
    CHECK( play(beat, "SFN.....|........")
                   == "A.B.7.8.|a.b.c.d." );
}

TEST_CASE("[Next] A break leads to the next part too")
{
    const auto beat = Beat().part("A.B.C.D.").breakFill("w.x.y.z.").part("a.b.c.d.");
    CHECK( play(beat, "SB.N....|........")
                   == "A.x.y.z.|a.b.c.d." );
}

TEST_CASE("[Next] A fill that is already playing leads to the next part itself")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.").transition("5.6.7.8.").part("a.b.c.d.");
    CHECK( play(beat, "SF.N....|........")
                   == "A.2.3.4.|a.b.c.d." );
}

TEST_CASE("[Next] Without a transition, a waiting fill leads to the next part")
{
    CHECK( play(Beat().part("A.B.C.D.").fill("....3.4.").part("a.b.c.d."), "SFN.....|........")
                                                                        == "A.B.3.4.|a.b.c.d." );
}

TEST_CASE("[Next] Jumping directly to a chosen part or stepping backwards uses the current transition")
{
    const auto beat = Beat()
        .part("A.B.C.D.").transition("1.2.3.4.")
        .part("a.b.c.d.").transition("5.6.7.8.")
        .part("W.X.Y.Z.");

    // Jump directly from part 0 to part 2 (skipping part 1)
    {
        Session session { beat };
        session.press('S');
        session.playUntil(1.0);
        batteur_go_to_part(session.player(), 2);
        session.playUntil(8.0);
        CHECK( batteur_get_part_index(session.player()) == 2 );
        CHECK( batteur_get_status(session.player()) == BATTEUR_PLAYING );
        CHECK( !session.timesOf('W').empty() );
        CHECK( session.timesOf('a').empty() );
    }

    // Step backwards from part 0 wraps to part 2, then part 1
    {
        Session session { beat };
        session.press('S');
        session.playUntil(1.0);
        batteur_previous(session.player());
        session.playUntil(5.0);
        CHECK( batteur_get_part_index(session.player()) == 2 );
        batteur_previous(session.player());
        session.playUntil(9.0);
        CHECK( batteur_get_part_index(session.player()) == 1 );
        CHECK( !session.timesOf('a').empty() );
    }

    // Out-of-range part indices (negative or >= numParts) are ignored
    {
        Session session { beat };
        session.press('S');
        session.playUntil(1.0);
        batteur_go_to_part(session.player(), -1);
        batteur_go_to_part(session.player(), 7);
        session.playUntil(5.0);
        CHECK( batteur_get_part_index(session.player()) == 0 );
        CHECK( session.timesOf('1').empty() );
    }

    // Selecting the current part plays its transition and restarts it
    {
        Session session { beat };
        session.press('S');
        session.playUntil(1.0);
        batteur_go_to_part(session.player(), 0);
        session.playUntil(5.0);
        CHECK( batteur_get_part_index(session.player()) == 0 );
        CHECK( !session.timesOf('3').empty() );
    }
}

TEST_CASE("[Ending] An ending with an explicit length is always heard from its first hit")
{
    const auto beat = Beat().part("A.B.C.D.").ending(wholeBars("1.2.3.4."));
    CHECK( play(beat, "SE......|........|........")
                   == "A.B.C.D.|1.2.3.4.|........" );
    CHECK( play(beat, "S......E|........|........")
                   == "A.B.C.D.|1.2.3.4.|........" );
    CHECK( statusDuring(beat, "S.E.....|........|........")
                           == "PPEEEEEE|EEEEEEEE|--------" );
}

TEST_CASE("[Ending] The main loop goes on up to the first hit of the ending")
{
    const auto ending = GENERATE(Pattern("....3.4."), wholeBars("....3.4."));
    CHECK( play(Beat().part("A.B.C.D.").ending(ending), "S.E.....|........")
                                                     == "A.B.3.4.|........" );
}

TEST_CASE("[Ending] After an intro, fill or transition, the main loop is back until an ending that starts late")
{
    const auto ending = GENERATE(Pattern("....y.z."), wholeBars("....y.z."));
    const auto beat = Beat()
        .intro("1.2.3.4.")
        .part("A.B.C.D.").fill("5.6.7.8.").transition("i.j.k.l.")
        .part("a.b.c.d.").ending(ending);
    CHECK( play(beat, "S......E|........|........")
                   == "1.2.3.4.|A.B.y.z.|........" );
    CHECK( play(beat, "S.......|F......E|........|........")
                   == "1.2.3.4.|A.6.7.8.|A.B.y.z.|........" );
    CHECK( play(beat, "S.......|N......E|........|........")
                   == "1.2.3.4.|A.j.k.l.|a.b.y.z.|........" );
}

TEST_CASE("[Ending] The ending replaces a fill or a transition that has not started yet")
{
    const auto beat = Beat().part("A.B.C.D.").fill("....3.4.").transition("....7.8.")
        .part("a.b.c.d.").ending(wholeBars("w.x.y.z."));
    CHECK( play(beat, "SFE.....|........|........")
                   == "A.B.C.D.|w.x.y.z.|........" );
    CHECK( play(beat, "SNE.....|........|........")
                   == "A.B.C.D.|w.x.y.z.|........" );
}

TEST_CASE("[Ending] An ending without an explicit length joins in like a fill")
{
    const auto beat = Beat().part("A.B.C.D.").ending("1.2.3.4.|5.......");
    CHECK( play(beat, "S.E.....|........|........|........")
                   == "A.B.3.4.|5.......|........|........" );
    CHECK( play(beat, "S......E|........|........|........")
                   == "A.B.C.D.|1.2.3.4.|5.......|........" );
}

TEST_CASE("[Ending] An ending does not wait for the end of a long loop")
{
    CHECK( play(Beat().part("A.B.C.D.|E.F.G.H.").ending(wholeBars("1.2.3.4.")), "S.E.....|........|........")
                                                                             == "A.B.C.D.|1.2.3.4.|........" );
}

TEST_CASE("[Ending] Without an ending, the beat stops on the next bar line")
{
    CHECK( play(Beat().part("A.B.C.D."), "S.E.....|........")
                                      == "A.B.C.D.|........" );

    // Even in the middle of a longer loop, intro, fill or transition
    const auto beat = Beat()
        .intro("i.j.k.l.|m.n.o.p.")
        .part("A.B.C.D.|E.F.G.H.").fill("1.2.3.4.|5.6.7.8.").transition("q.r.s.t.|u.v.w.x.")
        .part("a.b.c.d.");
    CHECK( play(beat, "S.E.....|........|........")
                   == "i.j.k.l.|........|........" );
    CHECK( play(beat, "S.......|........|.......E|........|........")
                   == "i.j.k.l.|m.n.o.p.|A.B.C.D.|........|........" );
    CHECK( play(beat, "S.......|........|F.E.....|........|........")
                   == "i.j.k.l.|m.n.o.p.|A.2.3.4.|........|........" );
    CHECK( play(beat, "S.......|........|N.E.....|........|........")
                   == "i.j.k.l.|m.n.o.p.|A.r.s.t.|........|........" );
    CHECK( statusDuring(beat, "S.......|........|..E.....|........")
                           == "IIIIIIII|IIIIIIII|PPEEEEEE|--------" );
}

TEST_CASE("[Ending] An ending can be asked for at any time")
{
    const auto beat = Beat()
        .intro("i.j.k.l.")
        .part("A.B.C.D.").fill("1.2.3.4.|5.6.7.8.").transition("p.q.r.s.|t.u.v.w.")
        .part("a.b.c.d.").ending(wholeBars("W.X.Y.Z."));

    // The intro, fill or transition is cut at the next bar line
    CHECK( play(beat, "S.E.....|........|........")
                   == "i.j.k.l.|W.X.Y.Z.|........" );
    CHECK( play(beat, "S.......|F.E.....|........|........")
                   == "i.j.k.l.|A.2.3.4.|W.X.Y.Z.|........" );
    CHECK( play(beat, "S.......|N.E.....|........|........")
                   == "i.j.k.l.|A.q.r.s.|W.X.Y.Z.|........" );
}

TEST_CASE("[Ending] Nothing else is heard once an ending is asked for")
{
    const auto beat = Beat()
        .part("A.B.C.D.").fill("1.2.3.4.").part("a.b.c.d.")
        .breakFill("5.6.7.8.").ending(wholeBars("W.X.Y.Z."));
    CHECK( play(beat, "S.E.F.N.|B.E.S.F.|........")
                   == "A.B.C.D.|W.X.Y.Z.|........" );
}

TEST_CASE("[Ending] Starting again goes back to the intro and the first part")
{
    const auto beat = Beat().intro("1.2.3.4.").part("A.B.C.D.").part("a.b.c.d.").ending("5.6.7.8.");
    CHECK( play(beat, "S.......|..N.....|..E.....|........|S.......|........")
                   == "1.2.3.4.|A.B.C.D.|a.b.7.8.|........|1.2.3.4.|A.B.C.D." );
}

TEST_CASE("[Stopped] Nothing is heard before start, whatever is pressed")
{
    const auto beat = Beat().part("A.B.C.D.").fill("1.2.3.4.").part("a.b.c.d.").breakFill("5.6.7.8.").ending("9.......");
    CHECK( play(beat, "F.N.B.E.|........|S.......")
                   == "........|........|A.B.C.D." );
    CHECK( statusDuring(beat, "F.N.B.E.|........|S.......")
                           == "--------|--------|PPPPPPPP" );
}

TEST_CASE("[Stopped] All off silences everything at once, from any status")
{
    const auto beat = Beat().intro("1.2.3.4.").part("A.B.C.D.").fill("5.6.7.8.").ending("9.......");
    CHECK( play(beat, "S.X.....|S.......|F.X.....|S.......")
                   == "1.2.....|1.2.3.4.|A.6.....|1.2.3.4." );
    CHECK( statusDuring(beat, "S.X.....|........")
                           == "II------|--------" );
}

TEST_CASE("[Ignored] Starting twice does not restart the beat")
{
    CHECK( play(Beat().part("A.B.C.D."), "S.S.....|....S...")
                                      == "A.B.C.D.|A.B.C.D." );
}

TEST_CASE("[Ignored] Fills, breaks and part changes are ignored during the intro")
{
    const auto beat = Beat().intro("1.2.3.4.").part("A.B.C.D.").fill("5.6.7.8.").part("a.b.c.d.").breakFill("w.x.y.z.");
    CHECK( play(beat, "S.F.N.B.|........")
                   == "1.2.3.4.|A.B.C.D." );
}

TEST_CASE("[Ignored] A fill or a break that the beat does not have changes nothing")
{
    CHECK( play(Beat().part("A.B.C.D."), "S.F...B.|........")
                                      == "A.B.C.D.|A.B.C.D." );
    CHECK( statusDuring(Beat().part("A.B.C.D."), "S.F...B.|........")
                                              == "PPPPPPPP|PPPPPPPP" );
}

TEST_CASE("[Invariant] The drummer never misses, doubles or moves a beat")
{
    // Every beat of a bar has its own hits, and a sequence has one of them on each
    // beat. Some leave their first beats to the main loop. Whatever two buttons are
    // pressed, and whenever, there must be one hit per beat until the end.
    const std::string allowed[] { "AE15IMaiwe", "BF26JNbjxf", "CG37KOckyg", "DH48LPdlzh" };
    const bool explicitLengths = GENERATE(false, true);
    const bool lateStarts = GENERATE(false, true);
    const bool hasEnding = GENERATE(false, true);
    CAPTURE( explicitLengths, lateStarts, hasEnding );
    const auto pattern = [&](std::string drawing, const char* lateDrawing = nullptr) {
        if (lateStarts && lateDrawing)
            drawing = lateDrawing;

        return explicitLengths ? wholeBars(drawing) : Pattern(drawing);
    };
    auto beat = Beat()
        .part(pattern("A.B.C.D.|E.F.G.H.")).fill(pattern("1.2.3.4.", "....3.4."))
        .transition(pattern("I.J.K.L.|M.N.O.P.", "..J.K.L.|M.N.O.P."))
        .part(pattern("a.b.c.d.")).fill(pattern("i.j.k.l.", "......l."))
        .breakFill(pattern("5.6.7.8.", "..6.7.8."));
    if (lateStarts)
        beat.intro(pattern("e.f.g.h."));

    if (hasEnding)
        beat.ending(pattern("w.x.y.z.", "....y.z."));

    const std::string timeline { "S.......|........|........|........|........|........" };
    for (size_t first = 1; first < 17; ++first) {
        for (size_t second = first + 1; second < 26; ++second) {
            for (char firstButton : { 'F', 'N', 'B', 'E' }) {
                for (char secondButton : { 'F', 'N', 'B', 'E' }) {
                    auto buttons = timeline;
                    if (buttons[first] == '|' || buttons[second] == '|')
                        continue;

                    buttons[first] = firstButton;
                    buttons[second] = secondButton;
                    Session session { beat, { 1 << 20 } };
                    const auto heard = playOnce(session, buttons);

                    bool isRight { heard.size() == buttons.size() }; // No simultaneous hits
                    bool hasEnded { false };
                    for (size_t i = 0; isRight && i < heard.size(); ++i) {
                        const size_t column = i % 9;
                        if (column == 8)
                            continue;

                        const bool isBeat = column % 2 == 0;
                        if (isBeat && heard[i] == '.')
                            hasEnded = true;
                        else if (isBeat)
                            isRight = !hasEnded && allowed[column / 2].find(heard[i]) != std::string::npos;
                        else
                            isRight = heard[i] == '.';
                    }

                    // The player never gets stuck in a fill or an ending
                    const bool ends = firstButton == 'E' || secondButton == 'E';
                    const auto status = batteur_get_status(session.player());
                    if (!isRight || hasEnded != ends || status != (ends ? BATTEUR_STOPPED : BATTEUR_PLAYING))
                        FAIL("Pressed " << buttons << "\nHeard   " << heard << "\nEnding with status " << status);
                }
            }
        }
    }
}

TEST_CASE("[Invariant] No beat is missed or doubled when pressing between the eighth notes")
{
    // Same with a single button, every 20th of a quarter over two bars. This goes
    // through the bar lines, the beats, and the last 0.7 quarter of the bars.
    const bool explicitLengths = GENERATE(false, true);
    const bool hasEnding = GENERATE(false, true);
    // In the second one, presses on a beat fall slightly before or after it
    const auto settings = GENERATE(Settings { 1000 }, Settings { 256, 44100.0, 97.3 });
    const auto pattern = [&](const char* drawing) {
        // The hi-hat is on every beat of every sequence
        auto hiHat = std::string(drawing);
        std::replace_if(hiHat.begin(), hiHat.end(), [](char c) { return c != '.' && c != '|'; }, 'h');
        const auto both = together(drawing, hiHat);
        return explicitLengths ? wholeBars(both) : Pattern(both);
    };
    auto beat = Beat()
        .part(pattern("A.B.C.D.|E.F.G.H.")).fill(pattern("1.2.3.4.")).transition(pattern("I.J.K.L."))
        .part(pattern("a.b.c.d.")) // Without a transition
        .breakFill(pattern("5.6.7.8."));
    if (hasEnding)
        beat.ending(pattern("w.x.y.z."));

    for (char button : { 'F', 'N', 'B', 'E' }) {
        for (int bar : { 0, 4 }) { // While the first part plays, then the second
            for (int step = 1; step <= 160; ++step) {
                const double time = bar * 4.0 + step / 20.0;
                Session session { beat, settings };
                session.press('S');
                if (bar > 0) {
                    session.playUntil(5.0);
                    session.press('N');
                }
                session.playUntil(time);
                session.press(button);
                session.playUntil(bar * 4.0 + 19.75);

                const auto hits = session.hits();
                CAPTURE( explicitLengths, hasEnding, settings.bpm, button, time );
                REQUIRE( session.timesOf('h').size() == hits.size() / 2 );
                bool onTheBeat { true };
                for (size_t i = 0; i < hits.size(); ++i)
                    onTheBeat = onTheBeat && std::abs(hits[i].time - static_cast<double>(i / 2)) < 1e-3;

                REQUIRE( onTheBeat );

                if (button == 'E') {
                    REQUIRE( hits.size() % 8 == 0 ); // Whole bars
                    REQUIRE( batteur_get_status(session.player()) == BATTEUR_STOPPED );
                } else {
                    REQUIRE( hits.size() == static_cast<size_t>(2 * (bar * 4 + 20)) );
                    REQUIRE( batteur_get_status(session.player()) == BATTEUR_PLAYING );
                }
            }
        }
    }
}
