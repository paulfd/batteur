#include "BundledBeats.h"
#include "DialModel.h"
#include "GestureLogic.h"
#include "TapTempo.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <vector>

#ifdef BATTEUR_TEST_MIDI_MAPPER
#include "MidiMapper.h"
#endif

using namespace batteur::ui;
using namespace batteur::plugin;

TEST_CASE("DialModel matches web dial ring mapping, durations, opacity, and fading", "[ui][dial]")
{
    REQUIRE(ringIndexForNote(49) == 0); // Cymbals
    REQUIRE(ringIndexForNote(42) == 1); // Hats
    REQUIRE(ringIndexForNote(45) == 2); // Toms
    REQUIRE(ringIndexForNote(38) == 3); // Snare
    REQUIRE(ringIndexForNote(36) == 4); // Kick
    REQUIRE(ringIndexForNote(12) == -1);

    REQUIRE(dialDivisions(4) == 4);
    REQUIRE(dialDivisions(8) == 2);
    REQUIRE(barDurationSeconds(4, 4, 120.0) == Catch::Approx(2.0));
    REQUIRE(barDurationSeconds(6, 8, 120.0) == Catch::Approx(1.5));

    REQUIRE(hitRadius(0.0f, 0.0f) == Catch::Approx(0.012f));
    REQUIRE(hitRadius(1.0f, 0.0f) == Catch::Approx(0.036f));
    REQUIRE(hitRadius(1.0f, 1.0f) == Catch::Approx(0.056f));

    REQUIRE(hitOpacity(0.0, 2.0) == Catch::Approx(1.0f));
    REQUIRE(hitOpacity(2.0, 2.0) == Catch::Approx(0.35f));
    REQUIRE(hitFlash(0.0) == Catch::Approx(1.0f));
    REQUIRE(hitFlash(0.2) == Catch::Approx(0.0f));

    DialModel model;
    model.setBeat(4, 4, {});
    model.setBarDuration(2.0);
    model.setState(0.0f, true, 0.0);
    model.addHit(36, 0.9f, 0.0f, 0.0);
    REQUIRE(model.marks().size() == 1);
    REQUIRE(model.interpolatedAngle(0.5) == Catch::Approx(kTurn * 0.25f));

    model.pruneAndStep(1.0);
    model.pruneAndStep(1.1);
    REQUIRE(model.namesOpacity() < 1.0f);
    REQUIRE(model.marks().size() == 1);

    model.pruneAndStep(2.1);
    REQUIRE(model.marks().empty());
}

TEST_CASE("TapTempo matches web site.test.mjs timings including 6/8", "[ui][tap]")
{
    TapTempo tap;
    REQUIRE(tap.tap(1000.0, 4) == 0);
    REQUIRE(tap.tap(1600.0, 4) == 100);
    REQUIRE(tap.tap(2210.0, 4) == 99); // average of 1000..2210
    REQUIRE(tap.tap(2800.0, 4) == 100);
    REQUIRE(tap.tap(9000.0, 4) == 0); // > 2000ms resets window
    REQUIRE(tap.tap(9400.0, 4) == 150);
    REQUIRE(tap.tap(9410.0, 4) == 293);

    tap.reset();
    const double eighth = 60000.0 / 70.0 / 2.0;
    int last = 0;
    for (int i = 0; i < 6; ++i)
        last = tap.tap(50000.0 + i * eighth, 8);

    REQUIRE(last == 70);
}

TEST_CASE("GestureLogic formats titles, details, labels, counters, and main switch views", "[ui][gesture]")
{
    REQUIRE(formatBeatTitle("Rock 6-8") == "Rock 6/8");
    REQUIRE(formatBeatTitle("Rock Driving") == "Rock Driving");
    REQUIRE(formatBeatDetails("Rock Driving", 4, 4, 120.0f) == "120");
    REQUIRE(formatBeatDetails("Rock 6-8", 6, 8, 70.0f) == "70");
    REQUIRE(formatBeatDetails("Jazz Waltz", 3, 4, 144.0f) == "3/4 at 144");

    REQUIRE(std::string(webStatusLabel(Status::Stopped)) == "Ready");
    REQUIRE(std::string(webStatusLabel(Status::Intro)) == "Intro");
    REQUIRE(std::string(webStatusLabel(Status::Playing)) == "Playing");
    REQUIRE(std::string(webStatusLabel(Status::Fill)) == "Fill");
    REQUIRE(std::string(webStatusLabel(Status::Next)) == "Moving on");
    REQUIRE(std::string(webStatusLabel(Status::Ending)) == "Ending");

    REQUIRE(fillCounterText(Status::Fill, 0, 6) == "1 of 6");
    REQUIRE(fillCounterText(Status::Playing, 0, 6).empty());

    std::vector<PartInfo> parts = {
        { "Ride", 6, false, false, 49, 0.8f },
        { "Ride 2", 4, false, false, 49, 0.8f }
    };
    auto v0 = computeMainSwitchView(Status::Playing, 0, parts, true, 0.1);
    REQUIRE(v0.canMove);
    REQUIRE(v0.holdSweep == 0.0f);
    REQUIRE(v0.comingPartIndex == -1);
    REQUIRE(!v0.moves);

    auto v1 = computeMainSwitchView(Status::Playing, 0, parts, true, 0.525);
    REQUIRE(v1.holdSweep == Catch::Approx(0.5f));
    REQUIRE(v1.comingPartIndex == 1);
    REQUIRE(!v1.moves);

    auto v2 = computeMainSwitchView(Status::Playing, 0, parts, true, 0.76);
    REQUIRE(v2.moves);
    REQUIRE(v2.holdSweep == Catch::Approx(1.0f));
    REQUIRE(v2.label == "Release for Ride 2");

    // A pedal holds the switch without any press in the window
    PlaybackState pedal;
    REQUIRE(mainHeldSeconds(false, 0.0, pedal) == 0.0);
    pedal.mainHeld = true;
    pedal.mainHoldProgress = 0.7f;
    auto vp = computeMainSwitchView(Status::Playing, 0, parts, true, mainHeldSeconds(false, 100.0, pedal));
    REQUIRE(vp.holdSweep == Catch::Approx(0.5f));
    REQUIRE(!vp.moves);
    pedal.mainHoldProgress = 1.0f;
    vp = computeMainSwitchView(Status::Playing, 0, parts, true, mainHeldSeconds(false, 100.0, pedal));
    REQUIRE(vp.moves);
    REQUIRE(mainHeldSeconds(true, 0.2, pedal) == Catch::Approx(0.2));

    std::vector<PartInfo> single = { { "Main", 4, false, false, 49, 0.8f } };
    auto vs = computeMainSwitchView(Status::Playing, 0, single, true, 0.9);
    REQUIRE(!vs.canMove);
    REQUIRE(!vs.showHoldLegend);
    REQUIRE(!vs.moves);

    const auto groups = groupBeatsByFamily(bundledBeats());
    REQUIRE(!groups.empty());
}

#ifdef BATTEUR_TEST_MIDI_MAPPER
TEST_CASE("MidiMapper handles default CC 64, learn, stealing, channel filter, describe, and JSON", "[ui][midi]")
{
    using batteur::standalone::MidiMapper;
    MidiMapper mapper;

    auto def = mapper.mapping(MidiMapper::Control::Main);
    REQUIRE(def.has_value());
    REQUIRE(def->type == MidiMapper::Type::CC);
    REQUIRE(def->number == 64);
    REQUIRE(def->channel == -1);
    REQUIRE(MidiMapper::describe(def) == "CC 64 (sustain)");
    REQUIRE(MidiMapper::describe(std::nullopt) == "Not set");

    std::array<MidiMapper::Trigger, 4> trigs {};
    size_t count = 0;
    const uint8_t sustainOn[3] = { 0xb0, 64, 127 };
    const uint8_t sustainOff[3] = { 0xb0, 64, 0 };
    REQUIRE(mapper.handleMessage(sustainOn, trigs, count).matched);
    REQUIRE(count == 1);
    REQUIRE(trigs[0].control == MidiMapper::Control::Main);
    REQUIRE(trigs[0].pressed);
    REQUIRE(mapper.handleMessage(sustainOff, trigs, count).matched);
    REQUIRE(count == 1);
    REQUIRE(!trigs[0].pressed);

    // Learn Note C2 on channel 10 (index 9)
    mapper.beginLearn(MidiMapper::Control::Main);
    const uint8_t c2Ch10[3] = { 0x99, 36, 100 };
    const auto learnRes = mapper.handleMessage(c2Ch10, trigs, count);
    REQUIRE(learnRes.matched);
    REQUIRE(learnRes.learned);
    REQUIRE(count == 0);
    REQUIRE(!mapper.learning().has_value());
    REQUIRE(mapper.lastMessage() == "Note C2, channel 10");
    REQUIRE(MidiMapper::describe(mapper.mapping(MidiMapper::Control::Main)) == "Note C2, channel 10");

    // Wrong channel ignored
    const uint8_t c2Ch1[3] = { 0x90, 36, 100 };
    REQUIRE(!mapper.handleMessage(c2Ch1, trigs, count).matched);
    REQUIRE(count == 0);

    // Conflict stealing when learning same message for Accent
    mapper.beginLearn(MidiMapper::Control::Accent);
    const auto stealRes = mapper.handleMessage(c2Ch10, trigs, count);
    REQUIRE(stealRes.matched);
    REQUIRE(stealRes.learned);
    REQUIRE(!mapper.mapping(MidiMapper::Control::Main).has_value());
    REQUIRE(mapper.mapping(MidiMapper::Control::Accent).has_value());

    // Learn Break
    mapper.beginLearn(MidiMapper::Control::Break);
    mapper.cancelLearn();
    REQUIRE(!mapper.learning().has_value());

    // JSON round-trip
    const auto json = mapper.toJson();
    MidiMapper restored;
    restored.fromJson(json);
    REQUIRE(!restored.mapping(MidiMapper::Control::Main).has_value());
    REQUIRE(restored.mapping(MidiMapper::Control::Accent).has_value());
    REQUIRE(MidiMapper::describe(restored.mapping(MidiMapper::Control::Accent)) == "Note C2, channel 10");
}
#endif
