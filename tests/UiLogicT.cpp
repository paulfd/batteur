#include "BundledBeats.h"
#include "DialModel.h"
#include "GestureLogic.h"
#include "TapTempo.h"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#ifdef BATTEUR_TEST_MIDI_MAPPER
#include "MidiMapper.h"
#endif

using namespace batteur::ui;
using namespace batteur::plugin;

namespace {

PlaybackState playingAt(float position, float tempo = 120.0f)
{
    PlaybackState state;
    state.status = Status::Playing;
    state.barPosition = std::fmod(position, 4.0f);
    state.sequencePosition = position;
    state.effectiveTempo = tempo;
    return state;
}

batteur::VariedNote hitAt(double position, uint8_t number, float busyness = -1.0f)
{
    batteur::VariedNote note { batteur::Note { position, 0.1, number, 0.5f } };
    note.busyness = busyness;
    return note;
}

/// A bar with a kick, a snare that leaves early, and a kick to add up to 1.25 times the tempo,
/// then the same bar
std::vector<batteur::VariedSequence> loopToVary()
{
    batteur::VariedSequence loop;
    for (double bar : { 0.0, 4.0 }) {
        loop.push_back(hitAt(bar, 36));
        loop.push_back(hitAt(bar + 1.0, 38, -0.5f));
        loop.push_back(hitAt(bar + 2.5, 36, 0.5f));
        loop.back().fastestSpeed = 1.25;
    }
    loop.totalBars = 2;
    return { loop };
}

const DialDot* find(const std::vector<DialDot>& dots, uint8_t note, float position)
{
    for (const auto& dot : dots) {
        if (dot.note == note && dot.position == Catch::Approx(position))
            return &dot;
    }
    return nullptr;
}

} // namespace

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

    REQUIRE(hitRadius(0.0f, 0.0f) == Catch::Approx(0.008f));
    REQUIRE(hitRadius(1.0f, 0.0f) == Catch::Approx(0.04f));
    REQUIRE(hitRadius(1.0f, 1.0f) == Catch::Approx(0.06f));

    REQUIRE(hitOpacity(0.0, 2.0) == Catch::Approx(1.0f));
    REQUIRE(hitOpacity(2.0, 2.0) == Catch::Approx(0.35f));
    REQUIRE(hitFlash(0.0) == Catch::Approx(1.0f));
    REQUIRE(hitFlash(0.2) == Catch::Approx(0.0f));

    DialModel model;
    model.setBeat(4, 4, 120.0, {});
    model.setState(playingAt(0.0f), 0.0);
    model.addHit({ 36, 0.9f, 0.0f }, 0.0);
    REQUIRE(model.marks().size() == 1);
    REQUIRE(model.interpolatedAngle(0.5) == Catch::Approx(kTurn * 0.25f));

    model.pruneAndStep(1.0);
    model.pruneAndStep(1.1);
    REQUIRE(model.namesOpacity() < 1.0f);
    REQUIRE(model.marks().size() == 1);

    model.pruneAndStep(2.1);
    REQUIRE(model.marks().empty());
}

TEST_CASE("The stopped dial shows what the feel changes", "[ui][dial]")
{
    DialModel model;
    model.setBeat(4, 4, 120.0, loopToVary());
    auto dots = model.dots(0.0);
    REQUIRE(dots.size() == 2);
    REQUIRE(dots[0].velocity == Catch::Approx(0.5f));
    REQUIRE(dots[0].opacity == Catch::Approx(0.6f));
    REQUIRE(dots[0].reachStart == dots[0].reachEnd);

    REQUIRE(model.setFeel({ 1.0f, 1.0f, 0.0f }, 1.0));
    REQUIRE(!model.setFeel({ 1.0f, 1.0f, 0.0f }, 1.0));
    dots = model.dots(1.0);
    REQUIRE(dots.size() == 3);
    const auto* added = find(dots, 36, 2.5f);
    REQUIRE(added);
    REQUIRE(added->hollow);
    REQUIRE(!dots[0].hollow);
    REQUIRE(dots[0].velocity > 0.5f);

    // Too fast for the added hit
    PlaybackState state;
    state.effectiveTempo = 180.0f;
    model.setState(state, 1.0);
    REQUIRE(model.dots(1.0).size() == 2);

    model.setFeel({ -1.0f, 0.0f, 0.0f }, 2.0);
    dots = model.dots(2.0);
    REQUIRE(find(dots, 36, 0.0f)->opacity == Catch::Approx(0.6f));
    REQUIRE(find(dots, 38, 1.0f)->opacity == Catch::Approx(0.12f));
}

TEST_CASE("The dial shows where the hits of a loose beat can be", "[ui][dial]")
{
    auto loops = loopToVary();
    for (auto& note : loops[0])
        note.looseShift = 0.1;

    DialModel model;
    model.setBeat(4, 4, 120.0, loops);
    model.setFeel({ 0.0f, 0.0f, -0.5f }, 0.0);
    const auto dots = model.dots(0.0);
    const auto* first = find(dots, 36, 0.0f);
    REQUIRE(first->reachStart == 0.0f); // Never before the bar
    REQUIRE(first->reachEnd == Catch::Approx(0.05f));
    const auto* snare = find(dots, 38, 1.0f);
    REQUIRE(snare->reachStart == Catch::Approx(0.95f));
    REQUIRE(snare->reachEnd == Catch::Approx(1.05f));

    // The positions are in beats, also when they are eighths
    model.setBeat(8, 8, 120.0, loops);
    REQUIRE(find(model.dots(0.0), 38, 2.0f)->reachEnd == Catch::Approx(2.1f));
}

TEST_CASE("The playing dial shows the hits that are about to come or leave", "[ui][dial]")
{
    DialModel model;
    model.setBeat(4, 4, 120.0, loopToVary());
    model.setState(playingAt(0.0f), 0.0);
    model.addHit({ 36, 0.5f, 0.0f }, 0.0);
    model.setState(playingAt(1.0f), 0.5);
    model.addHit({ 38, 0.5f, 1.0f }, 0.5);
    model.setState(playingAt(1.5f), 0.75);
    REQUIRE(model.dots(0.75).size() == 2);

    model.setFeel({ 1.0f, 0.0f, 0.0f }, 0.75);
    auto dots = model.dots(0.75);
    REQUIRE(find(dots, 36, 2.5f)->hollow);
    REQUIRE(dots.size() == 3);

    // The sizes follow the slider, also for what was played before
    model.setFeel({ 1.0f, 1.0f, 0.0f }, 0.8);
    REQUIRE(find(model.dots(0.8), 38, 1.0f)->velocity > 0.5f);

    model.setFeel({ -1.0f, 0.0f, 0.0f }, 0.9);
    dots = model.dots(0.9);
    REQUIRE(!find(dots, 36, 2.5f));
    REQUIRE(find(dots, 38, 1.0f)->opacity == Catch::Approx(0.12f));
    REQUIRE(find(dots, 36, 0.0f)->opacity > 0.3f);
}

TEST_CASE("The dial shows the same as the one of the web site", "[ui][dial]")
{
    // web/tests/dial.test.mjs goes through the same cases
    std::ifstream file { "tests/files/dial.json" };
    REQUIRE(file);
    const auto content = nlohmann::json::parse(file);
    for (const auto& test : content.at("cases")) {
        INFO(test.at("name").get<std::string>());
        const int beats = test.at("signature")[0];
        const int unit = test.at("signature")[1];
        const double bpm = test.at("bpm");
        std::vector<batteur::VariedSequence> loops;
        for (const auto& loop : test.at("loops")) {
            auto& sequence = loops.emplace_back();
            sequence.totalBars = loop.at("bars");
            for (const auto& hit : loop.at("hits")) {
                // As engine_describe_loops() lists them, in beats of the signature
                batteur::VariedNote note { batteur::Note { hit[0].get<double>() * 4.0 / unit, 0.1, hit[1], hit[2] } };
                note.busyness = hit[3];
                if (!hit[4].is_null())
                    note.fastestSpeed = hit[4].get<double>() / bpm;

                note.accent = hit[5];
                note.tightVelocity = hit[6];
                note.looseShift = hit[7].get<double>() * 4.0 / unit;
                sequence.push_back(note);
            }
        }

        DialModel model;
        model.setBeat(beats, unit, bpm, loops);
        PlaybackState state;
        for (const auto& step : test.at("steps")) {
            const double time = step.at("time");
            CAPTURE(time);
            if (step.contains("tempo"))
                state.effectiveTempo = step["tempo"];

            if (step.contains("feel")) {
                const auto& feel = step["feel"];
                model.setFeel({ feel.at("busyness"), feel.at("intensity"), feel.at("tightness") }, time);
            }
            if (step.contains("state")) {
                const auto& next = step["state"];
                state.barPosition = next.at("position");
                state.sequencePosition = next.at("sequencePosition");
                state.partIndex = next.at("part");
                state.status = next.at("looping") ? Status::Playing : next.at("playing") ? Status::Fill : Status::Stopped;
                model.setState(state, time);
                for (const auto& hit : next.at("hits"))
                    model.addHit({ hit.at("note"), hit.at("velocity"), hit.at("position") }, time);
            } else if (step.contains("tempo")) {
                model.setState(state, time); // While it is stopped
            }
            if (!step.contains("dots"))
                continue;

            const auto dots = model.dots(time);
            REQUIRE(dots.size() == step["dots"].size());
            for (size_t i = 0; i < dots.size(); ++i) {
                CAPTURE(i);
                const auto& expected = step["dots"][i];
                CHECK(dots[i].note == expected.at("note"));
                CHECK(dots[i].hollow == expected.at("isHollow"));
                const std::pair<const char*, float> values[] {
                    { "position", dots[i].position },
                    { "velocity", dots[i].velocity },
                    { "opacity", dots[i].opacity },
                    { "flash", dots[i].flash },
                    { "reachStart", dots[i].reachStart },
                    { "reachEnd", dots[i].reachEnd },
                };
                for (const auto& [key, value] : values) {
                    CAPTURE(key);
                    CHECK(value == Catch::Approx(expected.at(key).get<float>()).margin(1e-3));
                }
            }
        }
    }
}

TEST_CASE("The dial shows what comes in the second bar of a loop without an explicit length", "[ui][dial]")
{
    std::error_code error;
    const auto written = batteur::BeatDescription::buildFromString("test.json", R"({ "name": "Test", "bpm": 120, "parts": [ {
        "sequence": { "notes": [[0, 0.1, 36, 0.8], [1, 0.1, 42, 0.6], [5.5, 0.1, 42, 0.6], [6, 0.1, 42, 0.6]] } } ] })", error);
    REQUIRE(written);
    const batteur::VariedBeat beat { *written };
    DialModel model;
    model.setBeat(4, 4, 120.0, { beat.parts[0].loop });
    model.setState(playingAt(4.5f), 0.0);
    model.setFeel({ 0.0f, 0.1f, 0.0f }, 0.0);
    model.setFeel({ -0.01f, 0.1f, 0.0f }, 0.0);
    REQUIRE(find(model.dots(0.0), 42, 1.5f));
    REQUIRE(find(model.dots(0.0), 42, 2.0f));
}

TEST_CASE("The dial explains what it shows of the slider that moves", "[ui][dial]")
{
    const auto hint = [](ParamId param, float value, float change, Status status) { return std::string(feelHint(param, value, change, status)); };
    const std::string added { "Hollow hits will be added" };
    const std::string removed { "Faint hits will drop out" };
    REQUIRE(hint(ParamId::Busyness, 0.5f, 0.1f, Status::Playing) == added);
    REQUIRE(hint(ParamId::Busyness, 0.5f, -0.1f, Status::Playing) == removed);
    REQUIRE(hint(ParamId::Busyness, 0.5f, -0.1f, Status::Stopped) == added);
    REQUIRE(hint(ParamId::Busyness, -0.5f, 0.1f, Status::Stopped) == removed);
    REQUIRE(hint(ParamId::Busyness, 0.0f, 0.1f, Status::Stopped).empty());
    REQUIRE(hint(ParamId::Tightness, -0.5f, 0.1f, Status::Intro) == "Arcs show timing variation");
    REQUIRE(hint(ParamId::Tightness, 0.5f, 0.1f, Status::Playing).empty());
    REQUIRE(hint(ParamId::Intensity, 0.5f, 0.1f, Status::Playing).empty());
    for (const auto status : { Status::Fill, Status::Next, Status::Ending })
        REQUIRE(hint(ParamId::Busyness, 0.5f, 0.1f, status).empty());
}

TEST_CASE("TapTempo matches web site.test.mjs timings including 6/8", "[ui][tap]")
{
    TapTempo tap;
    REQUIRE(tap.tap(1000.0, 4, 4) == 0);
    REQUIRE(tap.tap(1600.0, 4, 4) == 100);
    REQUIRE(tap.tap(2210.0, 4, 4) == 99); // average of 1000..2210
    REQUIRE(tap.tap(2800.0, 4, 4) == 100);
    REQUIRE(tap.tap(9000.0, 4, 4) == 0); // > 2000ms resets window
    REQUIRE(tap.tap(9400.0, 4, 4) == 150);
    REQUIRE(tap.tap(9410.0, 4, 4) == 293);

    tap.reset();
    const double dottedQuarter = 60000.0 / 70.0 * 1.5;
    int last = 0;
    for (int i = 0; i < 6; ++i)
        last = tap.tap(50000.0 + i * dottedQuarter, 6, 8);

    REQUIRE(last == 70);
}

TEST_CASE("Compound eighth-note meters share the dotted-quarter pulse", "[ui][tap]")
{
    TapTempo tap;
    REQUIRE(tap.tap(0.0, 6, 8) == 0);
    REQUIRE(tap.tap(1000.0, 9, 8) == 90);
    REQUIRE(tap.tap(2000.0, 12, 8) == 90);
    REQUIRE(tap.tap(3000.0, 15, 8) == 90);
    REQUIRE(tap.tap(3500.0, 7, 8) == 0);
    REQUIRE(tap.tap(4000.0, 7, 8) == 60);
}

TEST_CASE("TapTempo accepts slow dotted quarters and forgets taps from a different pulse", "[ui][tap]")
{
    TapTempo tap;
    REQUIRE(tap.tap(0.0, 6, 8) == 0);
    REQUIRE(tap.tap(4500.0, 6, 8) == 20);
    REQUIRE(tap.tap(9001.0, 6, 8) == 0);
    REQUIRE(tap.tap(11251.0, 6, 8) == 40);

    REQUIRE(tap.tap(11500.0, 3, 8) == 0);
    REQUIRE(tap.tap(12000.0, 3, 8) == 60);
    REQUIRE(tap.tap(12500.0, 6, 8) == 0);
    REQUIRE(tap.tap(13250.0, 6, 8) == 120);
    REQUIRE(tap.tap(13500.0, 4, 4) == 0);
    REQUIRE(tap.tap(14000.0, 3, 4) == 120);
    REQUIRE(tap.tap(16001.0, 4, 4) == 0);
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
    // At 120 BPM: initial = 0.75s (settle 0.40 = 0.30s), step = 1.00s (settle 0.30)
    auto prog = [](double sec, double bpm, int n) {
        return static_cast<double>(holdProgress(sec, bpm, n));
    };
    auto v0 = computeMainSwitchView(Status::Playing, 0, parts, true, prog(0.1, 120.0, 2));
    REQUIRE(v0.canMove);
    REQUIRE(v0.showHoldLegend);
    REQUIRE(!v0.multiPartPick);
    REQUIRE(v0.holdSweep == 0.0f);
    REQUIRE(v0.comingPartIndex == -1);
    REQUIRE(!v0.moves);
    REQUIRE(!v0.cancels);

    auto v1 = computeMainSwitchView(Status::Playing, 0, parts, true, prog(0.525, 120.0, 2));
    REQUIRE(v1.holdSweep == Catch::Approx(0.5f));
    REQUIRE(v1.comingPartIndex == 1);
    REQUIRE(!v1.moves);

    // Inside Tier 1 settle plateau (0.75..1.05s): solid background (holdSweep == 0)
    auto v2Settle = computeMainSwitchView(Status::Playing, 0, parts, true, prog(0.90, 120.0, 2));
    REQUIRE(v2Settle.moves);
    REQUIRE(!v2Settle.cancels);
    REQUIRE(v2Settle.holdTier == 1);
    REQUIRE(v2Settle.holdSweep == 0.0f);
    REQUIRE(v2Settle.comingPartIndex == 1);
    REQUIRE(v2Settle.label == "Release for Ride 2");
    REQUIRE(v2Settle.hint == "Keep holding to cancel");

    // Past Tier 1 settle plateau (1.40s = 65% through 1.0s step -> (0.65 - 0.30) / 0.70 = 0.5)
    auto v2Sweep = computeMainSwitchView(Status::Playing, 0, parts, true, prog(1.40, 120.0, 2));
    REQUIRE(v2Sweep.moves);
    REQUIRE(v2Sweep.holdTier == 1);
    REQUIRE(v2Sweep.holdSweep == Catch::Approx(0.5f));

    auto vCancel = computeMainSwitchView(Status::Playing, 0, parts, true, prog(1.80, 120.0, 2));
    REQUIRE(vCancel.cancels);
    REQUIRE(!vCancel.moves);
    REQUIRE(vCancel.holdTier == 2);
    REQUIRE(vCancel.comingPartIndex == -1);
    REQUIRE(vCancel.label == "Cancel");
    REQUIRE(vCancel.hint == "Release to stay on Ride");

    // 3-part beat at fast tempo (220 BPM -> step clamped to 0.85s)
    std::vector<PartInfo> threeParts = {
        { "Hats", 4, false, false, 49, 0.8f },
        { "Open hats", 4, false, false, 49, 0.8f },
        { "Ride", 4, false, false, 49, 0.8f }
    };
    auto t1 = computeMainSwitchView(Status::Playing, 0, threeParts, true, prog(0.90, 220.0, 3));
    REQUIRE(t1.multiPartPick);
    REQUIRE(t1.moves);
    REQUIRE(t1.holdTier == 1);
    REQUIRE(t1.comingPartIndex == 1);
    REQUIRE(t1.label == "Release for Open hats");
    REQUIRE(t1.hint == "Keep holding for Ride");

    auto t2 = computeMainSwitchView(Status::Playing, 0, threeParts, true, prog(1.70, 220.0, 3));
    REQUIRE(t2.moves);
    REQUIRE(t2.holdTier == 2);
    REQUIRE(t2.comingPartIndex == 2);
    REQUIRE(t2.label == "Release for Ride");
    REQUIRE(t2.hint == "Keep holding to cancel");

    auto t3 = computeMainSwitchView(Status::Playing, 0, threeParts, true, prog(2.50, 220.0, 3));
    REQUIRE(t3.cancels);
    REQUIRE(!t3.moves);
    REQUIRE(t3.holdTier == 3);
    REQUIRE(t3.comingPartIndex == -1);
    REQUIRE(t3.label == "Cancel");
    REQUIRE(t3.hint == "Release to stay on Hats");

    // Slow tempo (85 BPM -> step clamped to 1.20s): 1.70s is still Tier 1 (0.75 + 1.20 = 1.95s)
    auto slow = computeMainSwitchView(Status::Playing, 0, threeParts, true, prog(1.70, 85.0, 3));
    REQUIRE(slow.moves);
    REQUIRE(slow.holdTier == 1);
    REQUIRE(slow.comingPartIndex == 1);
    REQUIRE(slow.holdSweep > 0.0f);

    // A pedal holds the switch without any press in the window
    PlaybackState pedal;
    pedal.effectiveTempo = 120.0f;
    REQUIRE(mainHoldProgress(false, 0.0, 2, pedal) == 0.0);
    pedal.mainHeld = true;
    pedal.mainHoldProgress = 0.7f; // 0.525s in Tier 0 (0.7 * 0.75s)
    auto vp = computeMainSwitchView(Status::Playing, 0, parts, true, mainHoldProgress(false, 100.0, 2, pedal));
    REQUIRE(vp.holdSweep == Catch::Approx(0.5f));
    REQUIRE(!vp.moves);
    pedal.mainHoldProgress = 1.1f; // Tier 1
    vp = computeMainSwitchView(Status::Playing, 0, parts, true, mainHoldProgress(false, 100.0, 2, pedal));
    REQUIRE(vp.moves);
    REQUIRE(vp.holdTier == 1);
    pedal.mainHoldProgress = 2.0f; // Cancel on 2-part beat
    vp = computeMainSwitchView(Status::Playing, 0, parts, true, mainHoldProgress(false, 100.0, 2, pedal));
    REQUIRE(vp.cancels);
    REQUIRE(mainHoldProgress(true, 0.75, 2, pedal) == Catch::Approx(1.0));

    std::vector<PartInfo> single = { { "Main", 4, false, false, 49, 0.8f } };
    auto vs = computeMainSwitchView(Status::Playing, 0, single, true, prog(0.9, 120.0, 1));
    REQUIRE(!vs.canMove);
    REQUIRE(!vs.showHoldLegend);
    REQUIRE(!vs.multiPartPick);
    REQUIRE(!vs.moves);
    REQUIRE(!vs.cancels);

    const auto groups = groupBeatsByFamily(bundledBeats());
    REQUIRE(!groups.empty());
}

TEST_CASE("TempoScrubber handles click threshold, dual-axis sensitivity, clamping, and scale", "[ui][tempo]")
{
    TempoScrubber s;

    // Movement below threshold is treated as a quick click (not dragging)
    s.begin(100.0f, 100.0f, 120, 1.0f);
    REQUIRE(!s.move(105.0f, 102.0f));
    REQUIRE(!s.dragging);
    REQUIRE(!s.end());

    // Coarse horizontal drag right (+80px) then left (-80px)
    s.begin(100.0f, 100.0f, 120, 1.0f);
    REQUIRE(s.move(140.0f, 100.0f).has_value());
    REQUIRE(s.dragging);
    const auto afterRight = s.move(180.0f, 100.0f);
    REQUIRE(afterRight == 156); // 120 + 80 * 0.45
    REQUIRE(s.move(100.0f, 100.0f) == 120);
    REQUIRE(s.end());
    REQUIRE(!s.active);
    REQUIRE(!s.dragging);

    // Fine vertical drag up (-80px) then down (+80px)
    s.begin(100.0f, 100.0f, 120, 1.0f);
    REQUIRE(s.move(100.0f, 60.0f).has_value());
    const auto afterUp = s.move(100.0f, 20.0f);
    REQUIRE(afterUp == 132); // 120 + 80 * 0.15
    REQUIRE(*afterUp - 120 < *afterRight - 120);
    REQUIRE(s.move(100.0f, 100.0f) == 120);
    REQUIRE(s.end());

    // Clamping at min (20) and max (300), including large negative deltas
    s.begin(0.0f, 0.0f, 290, 1.0f);
    REQUIRE(s.move(100.0f, 0.0f) == 300);
    REQUIRE(s.end());

    s.begin(0.0f, 0.0f, 30, 1.0f);
    REQUIRE(s.move(-100.0f, 0.0f) == 20);
    REQUIRE(s.end());

    // Scale invariance: at 2x zoom, threshold is 16px and +160px matches +80px at 1x
    s.begin(100.0f, 100.0f, 120, 2.0f);
    REQUIRE(!s.move(112.0f, 100.0f));
    REQUIRE(!s.dragging);
    REQUIRE(s.move(260.0f, 100.0f) == 156);
    REQUIRE(s.dragging);
    REQUIRE(s.end());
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

    MidiMapper::Triggers trigs {};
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

TEST_CASE("MidiMapper moves the sliders over a range", "[ui][midi]")
{
    using batteur::standalone::MidiMapper;
    using Control = MidiMapper::Control;
    MidiMapper mapper;
    MidiMapper::Triggers trigs {};
    size_t count = 0;
    const auto send = [&](MidiMapper& target, uint8_t status, uint8_t number, uint8_t value) {
        const uint8_t data[3] = { status, number, value };
        return target.handleMessage(data, trigs, count);
    };

    // Only a controller can move a slider, at any value
    mapper.beginLearn(Control::Intensity);
    REQUIRE(!send(mapper, 0x90, 60, 100).learned);
    REQUIRE(!send(mapper, 0xb0, 123, 0).learned); // All notes off
    REQUIRE(send(mapper, 0xb2, 11, 0).learned);
    REQUIRE(count == 1);
    REQUIRE(trigs[0].control == Control::Intensity);
    REQUIRE(trigs[0].position == -1.0f);

    mapper.setRange(Control::Intensity, -20, 60);
    MidiMapper restored;
    restored.fromJson(mapper.toJson());
    for (const auto& [value, expected] : { std::pair { 0, -0.2f }, { 127, 0.6f }, { 64, 0.2031f }, { 32, 0.0f } }) {
        CAPTURE(value);
        send(restored, 0xb2, 11, static_cast<uint8_t>(value));
        REQUIRE(count == 1);
        REQUIRE(std::abs(trigs[0].position - expected) < 1e-3f);
    }
    REQUIRE(!send(restored, 0xb0, 11, 127).matched); // Another channel

    // The ends can be the other way around, and another controller keeps them
    mapper.setRange(Control::Intensity, 100, 0);
    mapper.beginLearn(Control::Intensity);
    REQUIRE(send(mapper, 0xb0, 1, 0).learned);
    REQUIRE(trigs[0].position == 1.0f);

    // Both values around the middle stand for it
    mapper.setRange(Control::Intensity, -100, 100);
    for (const uint8_t value : { 63, 64 }) {
        send(mapper, 0xb0, 1, value);
        REQUIRE(trigs[0].position == 0.0f);
    }

    // A switch that learns the controller takes it from the slider
    mapper.beginLearn(Control::Accent);
    send(mapper, 0xb0, 1, 127);
    REQUIRE(!mapper.mapping(Control::Intensity).has_value());
}
#endif
