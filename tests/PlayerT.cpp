// What cannot be reached through the C API. See BehaviorT.cpp and EdgeCasesT.cpp
// for how the player behaves.
#include "Player.h"
#include "VariedBeat.h"
#include <catch2/catch_test_macros.hpp>

using namespace batteur;

namespace {

BeatDescription makeBeat()
{
    BeatDescription beat;
    beat.name = "Test beat";
    beat.bpm = 120.0f;
    beat.quartersPerBar = 4.0;
    beat.signature = { 4, 4 };
    Part part;
    part.name = "First";
    part.mainLoop.emplace_back(0.0, 0.25, uint8_t { 36 }, 0.8f);
    beat.parts.push_back(part);
    return beat;
}

}

TEST_CASE("[Player] Fresh player")
{
    Player player;
    CHECK( player.getState() == Player::State::Stopped );
    CHECK( player.getBeat() == nullptr );
    CHECK( player.getSequencePosition() == 0.0 );
}

TEST_CASE("[Player] A beat without parts is rejected")
{
    Player player;
    CHECK( !player.loadBeat(VariedBeat { BeatDescription {} }) );
    CHECK( player.getBeat() == nullptr );
}

TEST_CASE("[Player] Commands are refused rather than waited for when too many are pending")
{
    const VariedBeat beat { makeBeat() };
    Player player;
    REQUIRE( player.loadBeat(beat) );
    int accepted { 0 };
    for (int i = 0; i < 128; ++i)
        accepted += player.start() ? 1 : 0;

    CHECK( accepted > 0 );
    CHECK( accepted < 128 );
}

TEST_CASE("[Player] goToPart and previous select arbitrary parts and wrap cleanly")
{
    BeatDescription beat = makeBeat();
    for (int i = 1; i < 3; ++i) {
        Part part;
        part.name = "Part " + std::to_string(i + 1);
        part.mainLoop.emplace_back(0.0, 0.25, static_cast<uint8_t>(36 + i), 0.8f);
        beat.parts.push_back(part);
    }

    const VariedBeat varied { beat };
    Player player;
    player.setSampleRate(48000.0);
    REQUIRE( player.loadBeat(varied) );
    REQUIRE( player.startWithoutIntro() );
    player.tick(24000); // 0.5s into bar 0 (2s bar at 120 BPM)
    CHECK( player.getPartIndex() == 0 );

    CHECK( !player.goToPart(-1) );
    REQUIRE( player.goToPart(2) );
    player.tick(96000); // advance past bar line
    CHECK( player.getPartIndex() == 2 );

    REQUIRE( player.previous() );
    player.tick(96000);
    CHECK( player.getPartIndex() == 1 );

    // Out-of-range indices are ignored
    REQUIRE( player.goToPart(4) );
    player.tick(96000);
    CHECK( player.getPartIndex() == 1 );
    CHECK( player.getState() == Player::State::Playing );

    // Selecting the current part replays its transition and stays on it
    REQUIRE( player.goToPart(1) );
    player.tick(1024);
    CHECK( player.getState() == Player::State::Next );
    player.tick(96000);
    CHECK( player.getPartIndex() == 1 );
    CHECK( player.getState() == Player::State::Playing );
}
