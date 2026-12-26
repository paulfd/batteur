// What cannot be reached through the C API. See BehaviorT.cpp and EdgeCasesT.cpp
// for how the player behaves.
#include "Player.h"
#include <catch2/catch_test_macros.hpp>
#include <string>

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
    CHECK( player.getBeatDescription() == nullptr );
    CHECK( player.getCurrentSequence() == nullptr );
    CHECK( player.getCurrentPartName() == nullptr );
    CHECK( player.getSequencePosition() == 0.0 );
}

TEST_CASE("[Player] A beat without parts is rejected")
{
    Player player;
    CHECK( !player.loadBeatDescription(BeatDescription {}) );
    CHECK( player.getBeatDescription() == nullptr );
}

TEST_CASE("[Player] The current part and sequence can be inspected")
{
    const auto beat = makeBeat();
    Player player;
    player.setNoteCallback([](int, uint8_t, float) {});
    REQUIRE( player.loadBeatDescription(beat) );
    CHECK( std::string(player.getCurrentPartName()) == "First" );

    player.start();
    player.tick(24000);
    CHECK( player.getCurrentSequence() == &beat.parts[0].mainLoop );
    CHECK( player.getSequencePosition() == 1.0 );
}

TEST_CASE("[Player] Suspending the callback freezes the player")
{
    const auto beat = makeBeat();
    int numEvents { 0 };
    Player player;
    player.setNoteCallback([&](int, uint8_t, float) { ++numEvents; });
    REQUIRE( player.loadBeatDescription(beat) );
    player.start();

    player.suspendCallback();
    player.tick(24000);
    CHECK( numEvents == 0 );
    CHECK( player.getSequencePosition() == 0.0 );

    player.resumeCallback();
    player.tick(24000);
    CHECK( numEvents == 2 );
}

TEST_CASE("[Player] Commands are refused rather than waited for when too many are pending")
{
    const auto beat = makeBeat();
    Player player;
    REQUIRE( player.loadBeatDescription(beat) );
    int accepted { 0 };
    for (int i = 0; i < 128; ++i)
        accepted += player.start() ? 1 : 0;

    CHECK( accepted > 0 );
    CHECK( accepted < 128 );
}
