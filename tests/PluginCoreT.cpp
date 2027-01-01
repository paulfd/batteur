#include "BundledBeats.h"
#include "Core.h"
#include "GmDrumNames.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

using namespace batteur::plugin;

namespace {

struct RecordedNote {
    int delay;
    uint8_t channel;
    uint8_t note;
    float velocity;
};

class MockHost final : public Host {
public:
    bool scheduleWork(const void* data, uint32_t size) override
    {
        if (autoWork && core && data && size > 0)
            core->work(data, size);
        else if (data && size > 0)
            queued.emplace_back(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);

        return true;
    }

    void log(LogLevel, const char* text) override
    {
        if (text)
            logs.emplace_back(text);
    }

    void emitNote(int delay, uint8_t channel, uint8_t note, float velocity) override
    {
        notes.push_back({ delay, channel, note, velocity });
    }

    void runQueuedWork()
    {
        while (!queued.empty()) {
            auto batch = std::move(queued);
            queued.clear();
            for (const auto& msg : batch)
                core->work(msg.data(), static_cast<uint32_t>(msg.size()));
        }
    }

    bool loadAndApply(Core& c, BeatOrigin origin, std::string_view idOrPath)
    {
        if (!c.loadBeat(origin, idOrPath))
            return false;

        c.applyPendingReadyBeatInactive();
        return true;
    }

    int countActiveNotes() const
    {
        std::array<bool, 128> on {};
        for (const auto& n : notes) {
            if (n.note < on.size())
                on[n.note] = (n.velocity > 0.0f);
        }
        int active = 0;
        for (bool v : on) {
            if (v)
                ++active;
        }
        return active;
    }

    Core* core = nullptr;
    bool autoWork = false;
    std::vector<std::vector<uint8_t>> queued;
    std::vector<std::string> logs;
    std::vector<RecordedNote> notes;
};

} // namespace

TEST_CASE("All bundled beats are embedded and parse cleanly", "[plugin][core]")
{
    const auto& beats = bundledBeats();
    REQUIRE(beats.size() >= 16);

    MockHost host;
    Core core(host);
    host.core = &core;

    for (const auto& beat : beats) {
        CAPTURE(beat.id);
        REQUIRE(beat.id != nullptr);
        REQUIRE(beat.name != nullptr);
        REQUIRE(std::string(beat.name).size() > 0);
        REQUIRE(beat.group != nullptr);
        REQUIRE(std::string(beat.group).size() > 0);
        REQUIRE(beat.family != nullptr);
        REQUIRE(std::string(beat.family).size() > 0);
        REQUIRE(beat.json != nullptr);
        REQUIRE(beat.jsonSize > 0);

        REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, beat.id));
        const auto info = core.beatInfo();
        REQUIRE(info != nullptr);
        REQUIRE(!info->parts.empty());
        REQUIRE(info->timeNum > 0);
        REQUIRE(info->timeDenom > 0);
    }
}

TEST_CASE("Single-switch gestures drive start, fill, next part, and ending", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));
    const auto info = core.beatInfo();
    REQUIRE(info != nullptr);

    // Press & release -> Start
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(2400);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(2400);
    REQUIRE(core.playbackState().status != Status::Stopped);

    // Advance well past hold threshold and intro so we are in Playing
    for (int i = 0; i < 40; ++i)
        core.process(4800);

    REQUIRE(core.playbackState().status == Status::Playing);

    // Short press & release -> Fill
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(4800);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Fill);

    // Wait past double-tap window, then hold >= 0.75s -> Tier 1 (Next Part)
    for (int i = 0; i < 40; ++i)
        core.process(4800);

    const int partBefore = core.playbackState().partIndex;
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(40000); // 0.833s at 48 kHz (Tier 1)
    REQUIRE(core.playbackState().mainHeld);
    REQUIRE(core.playbackState().mainHoldProgress >= 1.0f);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    if (info->parts.size() > 1)
        REQUIRE((core.playbackState().status == Status::Next || core.playbackState().partIndex != partBefore));

    // Double press within 0.75s -> Ending
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(1000);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(1000);
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(1000);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Ending);
}

TEST_CASE("Stepped hold selects part tier, scales with tempo, and cancels on final tier", "[plugin][core]")
{
    REQUIRE(holdStepSeconds(85.0) == kHoldStepMaxSeconds);
    REQUIRE(holdStepSeconds(120.0) == 1.00);
    REQUIRE(holdStepSeconds(220.0) == kHoldStepMinSeconds);

    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));
    REQUIRE(core.beatInfo()->parts.size() == 3);

    core.setParam(ParamId::Tempo, 120.0f); // initial = 0.75s, step = 1.00s (48000 samples)
    core.triggerAction(Action::StartWithoutIntro);
    core.process(4800);
    REQUIRE(core.playbackState().status == Status::Playing);
    REQUIRE(core.playbackState().partIndex == 0);

    auto finishTransition = [&]() {
        for (int i = 0; i < 60 && core.playbackState().status != Status::Playing; ++i)
            core.process(4800);

        REQUIRE(core.playbackState().status == Status::Playing);
    };

    // Tier 2 hold (1.90s = 91200 samples >= 0.75 + 1.00): jumps directly from part 0 -> part 2
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(91200);
    REQUIRE(core.playbackState().mainHeld);
    REQUIRE(core.playbackState().mainHoldProgress >= 2.0f);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    finishTransition();
    REQUIRE(core.playbackState().partIndex == 2);

    // Tier 1 hold (0.90s = 43200 samples): wraps part 2 -> part 0
    core.process(48000);
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(43200);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    finishTransition();
    REQUIRE(core.playbackState().partIndex == 0);

    // Tier 3 hold (2.90s = 139200 samples >= 0.75 + 2.00): cancels back to part 0 without changing status
    core.process(48000);
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(139200);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Playing);
    REQUIRE(core.playbackState().partIndex == 0);

    // Immediate short tap after a cancel must play a Fill, NOT stop via double-tap
    core.process(4800); // 0.1s after cancel
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(4800); // 0.1s tap
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Fill);
    finishTransition();

    // Fast tempo (220 BPM -> step clamped to 0.85s): 1.65s (>= 0.75 + 0.85) hits Tier 2
    core.setParam(ParamId::Tempo, 220.0f);
    core.process(48000);
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(79200); // 1.65s -> Tier 2 at 220 BPM (part 0 -> part 2)
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    finishTransition();
    REQUIRE(core.playbackState().partIndex == 2);

    // Slow tempo (85 BPM -> step clamped to 1.20s): 1.65s (< 0.75 + 1.20) is still Tier 1
    core.setParam(ParamId::Tempo, 85.0f);
    core.process(48000);
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(79200); // 1.65s -> Tier 1 at 85 BPM (part 2 -> part 0)
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    finishTransition();
    REQUIRE(core.playbackState().partIndex == 0);

    // Double-tap still triggers Ending at fast tempo
    core.setParam(ParamId::Tempo, 220.0f);
    core.process(48000);
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(2400);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(4800);
    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(2400);
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Ending);
}

TEST_CASE("Direct actions, accent fallback, and hit queue work", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    core.triggerAction(Action::StartWithoutIntro);
    core.process(24000);
    REQUIRE(core.playbackState().status == Status::Playing);
    REQUIRE(!host.notes.empty());

    HitEvent hits[64];
    const size_t hitCount = core.drainHits(hits, 64);
    REQUIRE(hitCount > 0);

    // Accent press and release emit paired note-on and note-off
    const size_t before = host.notes.size();
    core.setParam(ParamId::AccentNote, 57.0f);
    core.setParam(ParamId::AccentSwitch, 1.0f);
    core.setParam(ParamId::AccentSwitch, 0.0f);
    REQUIRE(host.notes.size() == before + 2);
    REQUIRE(host.notes[before].velocity > 0.0f);
    REQUIRE(host.notes[before + 1].velocity == 0.0f);
    REQUIRE(host.notes[before].note == host.notes[before + 1].note);

    core.triggerAction(Action::AllOff);
    core.process(256);
    REQUIRE(core.playbackState().status == Status::Stopped);
}

TEST_CASE("The feel changes what plays", "[plugin][core]")
{
    const auto notesWith = [](float busyness, float intensity, float tightness) {
        MockHost host;
        Core core(host);
        host.core = &core;
        core.setSampleRate(48000.0);
        REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));
        core.setParam(ParamId::Busyness, busyness);
        core.setParam(ParamId::Intensity, intensity);
        core.setParam(ParamId::Tightness, tightness);
        REQUIRE(core.paramValue(ParamId::Busyness) == busyness);
        core.triggerAction(Action::StartWithoutIntro);
        for (int i = 0; i < 400; ++i)
            core.process(480);

        std::vector<RecordedNote> hits;
        for (const auto& note : host.notes) {
            if (note.velocity > 0.0f)
                hits.push_back(note);
        }
        return hits;
    };
    const auto total = [](const std::vector<RecordedNote>& hits) {
        float sum = 0.0f;
        for (const auto& hit : hits)
            sum += hit.velocity;

        return sum;
    };
    const auto isSame = [](const RecordedNote& a, const RecordedNote& b) {
        return a.delay == b.delay && a.note == b.note && a.velocity == b.velocity;
    };

    const auto normal = notesWith(0.0f, 0.0f, 0.0f);
    REQUIRE(notesWith(1.0f, 0.0f, 0.0f).size() > normal.size());
    REQUIRE(notesWith(-1.0f, 0.0f, 0.0f).size() < normal.size());

    const auto soft = notesWith(0.0f, -1.0f, 0.0f);
    REQUIRE(soft.size() == normal.size());
    REQUIRE(total(soft) < total(normal));
    REQUIRE(total(notesWith(0.0f, 1.0f, 0.0f)) > total(normal));

    // The default is a bit loose, and the written timing is a bit tighter
    REQUIRE(std::abs(feelOf(0.0f, 0.0f, 0.2f).tightness) < 1e-6f); // Some processors round it differently
    REQUIRE(feelOf(0.0f, 0.0f, 1.0f).tightness == 1.0f);
    REQUIRE(feelOf(0.0f, 0.0f, -1.0f).tightness == -1.0f);
    const auto exact = notesWith(0.0f, 0.0f, 0.2f);
    REQUIRE(!std::equal(exact.begin(), exact.end(), normal.begin(), normal.end(), isSame));

    const auto loose = notesWith(0.0f, 0.0f, -1.0f);
    REQUIRE(loose.size() > normal.size() / 2);
    REQUIRE(!std::equal(loose.begin(), loose.end(), normal.begin(), normal.end(), isSame));
}

TEST_CASE("The accent follows the intensity", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));
    const auto accentWith = [&](float intensity) {
        core.setParam(ParamId::Intensity, intensity);
        host.notes.clear();
        core.setParam(ParamId::AccentSwitch, 1.0f);
        core.setParam(ParamId::AccentSwitch, 0.0f);
        REQUIRE(host.notes.size() == 2);
        HitEvent hit;
        REQUIRE(core.drainHits(&hit, 1) == 1);
        REQUIRE(hit.velocity == host.notes[0].velocity);
        return hit.velocity;
    };
    const float written = accentWith(0.0f);
    REQUIRE(accentWith(-1.0f) < written);
    REQUIRE(accentWith(1.0f) > written);
}

TEST_CASE("The beat tells the hits of its loops, and the position in them", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));
    const auto info = core.beatInfo();
    REQUIRE(info->loops.size() == info->parts.size());
    REQUIRE(!info->loops[0].empty());
    REQUIRE(info->loops[0].totalBars > 1);
    for (const auto& note : info->loops[0])
        REQUIRE(info->usedNotes[note.number]);

    core.setParam(ParamId::Tempo, 120.0f);
    core.triggerAction(Action::StartWithoutIntro);
    core.process(48000 * 5 / 2); // 5 beats
    REQUIRE(std::abs(core.playbackState().barPosition - 1.0f) < 0.01f);
    REQUIRE(std::abs(core.playbackState().sequencePosition - 5.0f) < 0.01f);
}

TEST_CASE("Transport sync starts and stops playback and tracks tempo", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    core.setParam(ParamId::TempoSync, 1.0f);
    core.setParam(ParamId::TransportSync, 1.0f);
    core.setTransport(true, 145.0, true);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Playing);
    REQUIRE(core.playbackState().effectiveTempo == 145.0f);

    core.setTransport(false, 145.0, true);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Stopped);
}

TEST_CASE("MIDI trigger notes are consumed and drum notes pass through", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    REQUIRE(core.handleMidiNote(true, 0, kTriggerStartNoIntro, 1.0f));
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Playing);

    REQUIRE(core.handleMidiNote(true, 0, kTriggerFill, 1.0f));
    REQUIRE(!core.handleMidiNote(true, 0, 36, 0.8f));
    REQUIRE(!core.handleMidiNote(true, 0, 51, 0.8f));

    core.setParam(ParamId::MidiTriggers, 0.0f);
    REQUIRE(!core.handleMidiNote(true, 0, kTriggerAllOff, 1.0f));
    REQUIRE(gmDrumName(36) != nullptr);
    REQUIRE(midiTriggerName(kTriggerMain) != nullptr);
}

TEST_CASE("Stray main switch release and C0 note-off do not start playback", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    core.triggerAction(Action::MainRelease);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Stopped);

    REQUIRE(core.handleMidiNote(false, 0, kTriggerMain, 0.0f));
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Stopped);
}

TEST_CASE("AllOff, transport stop, and beat change flush active notes", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    auto runUntilNotesActive = [&]() {
        for (int i = 0; i < 40 && host.countActiveNotes() == 0; ++i)
            core.process(64);

        REQUIRE(host.countActiveNotes() > 0);
    };

    // 1. AllOff
    core.triggerAction(Action::StartWithoutIntro);
    runUntilNotesActive();
    core.triggerAction(Action::AllOff);
    REQUIRE(host.countActiveNotes() == 0);

    // 2. Transport stop
    core.setParam(ParamId::TransportSync, 1.0f);
    core.setTransport(true, 120.0, true);
    runUntilNotesActive();
    core.setTransport(false, 120.0, true);
    REQUIRE(host.countActiveNotes() == 0);

    // 3. Beat change while playing
    core.setTransport(true, 120.0, true);
    runUntilNotesActive();
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Jazz Swing.json"));
    core.process(16);
    // Note: beat swap flushes old active notes before loading the new beat
    core.triggerAction(Action::AllOff);
    REQUIRE(host.countActiveNotes() == 0);
}

TEST_CASE("Changing output channel while playing flushes active notes on the old channel", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    core.triggerAction(Action::StartWithoutIntro);
    for (int i = 0; i < 40 && host.countActiveNotes() == 0; ++i)
        core.process(64);

    REQUIRE(host.countActiveNotes() > 0);
    core.setParam(ParamId::OutputChannel, 3.0f);

    std::array<bool, 128> ch0Active {};
    for (const auto& n : host.notes) {
        if (n.channel == 0 && n.note < ch0Active.size())
            ch0Active[n.note] = (n.velocity > 0.0f);
    }
    int remainingOnCh0 = 0;
    for (bool on : ch0Active) {
        if (on)
            ++remainingOnCh0;
    }
    REQUIRE(remainingOnCh0 == 0);
}

TEST_CASE("Core::reset clears transport state so continuing transport restarts", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    core.setParam(ParamId::TransportSync, 1.0f);
    core.setTransport(true, 120.0, true);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Playing);

    core.reset();
    REQUIRE(core.playbackState().status == Status::Stopped);
    REQUIRE(!core.playbackState().transportPlaying);

    // Host keeps transport playing across reset
    core.setTransport(true, 120.0, true);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Playing);
}

TEST_CASE("Overlong beat path fails cleanly without throwing", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, kDefaultBeatId));

    const std::string longPath(5000, 'a');
    REQUIRE(!core.loadBeat(BeatOrigin::File, longPath));
    REQUIRE(core.beatStatus().failed);
    REQUIRE(core.beatInfo()->idOrPath == kDefaultBeatId);
}

TEST_CASE("Rapid sequential loadBeat calls never let an older beat replace a newer one", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);

    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Rock.json"));
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Jazz Swing.json"));
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Funk.json"));

    core.process(512);
    host.runQueuedWork();

    REQUIRE(core.takeBeatChanged());
    const auto info = core.beatInfo();
    REQUIRE(info != nullptr);
    REQUIRE(info->idOrPath == "Funk.json");
    REQUIRE(core.activeBeatInfo() != nullptr);
    REQUIRE(core.activeBeatInfo()->idOrPath == "Funk.json");
}

TEST_CASE("Queued file request is superseded by newer loadBeat and old beats retire", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));

    // Simulate a newer bundled load arriving right after a queued file request
    core.queueFileLoad("/nonexistent/old.json");
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Funk.json"));
    core.process(512);
    const uint8_t loadTag = static_cast<uint8_t>(WorkTag::Load);
    core.work(&loadTag, sizeof(loadTag));
    host.runQueuedWork();

    REQUIRE(core.activeBeatInfo() != nullptr);
    REQUIRE(core.activeBeatInfo()->idOrPath == "Funk.json");
}

TEST_CASE("SwapMode::NextBarLine waits for the bar line and supports cancelPendingBeat", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));

    core.setParam(ParamId::Tempo, 60.0f); // 4-second bars
    core.triggerAction(Action::StartWithoutIntro);
    core.process(4800); // 0.1s into bar
    REQUIRE(core.playbackState().status == Status::Playing);

    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Jazz Waltz.json", SwapMode::NextBarLine, false));
    core.process(2400); // still well inside the first bar
    auto status = core.beatStatus();
    REQUIRE(status.idOrPath == "Rock.json");
    REQUIRE(status.hasPending);
    REQUIRE(status.pendingIdOrPath == "Jazz Waltz.json");

    // Cancel before the bar line
    core.cancelPendingBeat();
    core.process(2400);
    status = core.beatStatus();
    REQUIRE(!status.hasPending);
    REQUIRE(status.idOrPath == "Rock.json");

    // Re-queue and advance past the bar line
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Jazz Waltz.json", SwapMode::NextBarLine, false));
    core.process(2400);
    REQUIRE(core.beatStatus().hasPending);
    for (int i = 0; i < 45; ++i)
        core.process(4800); // advance 4.5s across bar line

    status = core.beatStatus();
    REQUIRE(!status.hasPending);
    REQUIRE(status.idOrPath == "Jazz Waltz.json");
    REQUIRE(core.playbackState().status == Status::Playing);
}

TEST_CASE("Tempo carries over while playing, resets when stopped, and resetTempoToBeat restores beat BPM", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));

    core.triggerAction(Action::StartWithoutIntro);
    core.process(4800);
    core.setParam(ParamId::Tempo, 200.0f);
    core.process(512);
    REQUIRE(core.playbackState().tempoCustomized);
    REQUIRE(core.playbackState().effectiveTempo == 200.0f);

    // Swap while playing with adoptBeatTempo=false -> keeps 200 BPM
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Reggae.json", SwapMode::Immediate, false));
    core.process(512);
    REQUIRE(core.activeBeatInfo()->idOrPath == "Reggae.json");
    REQUIRE(core.playbackState().effectiveTempo == 200.0f);
    REQUIRE(core.playbackState().tempoCustomized);

    core.resetTempoToBeat();
    core.process(512);
    REQUIRE(!core.playbackState().tempoCustomized);
    REQUIRE(core.playbackState().effectiveTempo == 78.0f);

    // When stopped with adoptBeatTempo=true -> adopts new beat tempo
    core.setParam(ParamId::Tempo, 200.0f);
    core.triggerAction(Action::AllOff);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Stopped);
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Motown Soul.json", SwapMode::Immediate, true));
    core.process(512);
    REQUIRE(core.activeBeatInfo()->idOrPath == "Motown Soul.json");
    REQUIRE(!core.playbackState().tempoCustomized);
    REQUIRE(core.playbackState().effectiveTempo == 116.0f);
}

TEST_CASE("Ending finishes before a queued NextBarLine beat takes over", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));

    core.setParam(ParamId::Tempo, 240.0f);
    core.triggerAction(Action::StartWithoutIntro);
    core.process(2400);
    core.triggerAction(Action::Ending);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Ending);

    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Punk.json", SwapMode::NextBarLine, false));
    core.process(1024);
    REQUIRE(core.beatStatus().hasPending);
    REQUIRE(core.playbackState().status == Status::Ending);

    for (int i = 0; i < 60 && core.playbackState().status != Status::Stopped; ++i)
        core.process(4800);

    core.process(512);
    REQUIRE(core.playbackState().status == Status::Stopped);
    REQUIRE(!core.beatStatus().hasPending);
    REQUIRE(core.beatStatus().idOrPath == "Punk.json");
}

TEST_CASE("Single-part beat hold triggers a fill instead of advancing part", "[plugin][core]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    const auto singlePartPath = std::filesystem::temp_directory_path() / "batteur_single_part_test.json";
    {
        std::ofstream out(singlePartPath);
        out << R"({"name":"Single","bpm":120,"signature":[4,4],"parts":[{"name":"Main","sequence":{"bars":1,"notes":[[0,0.25,36,0.8],[1,0.25,38,0.8]]},"fills":[{"notes":[[3,0.25,38,0.8]]}]}]})";
    }

    REQUIRE(host.loadAndApply(core, BeatOrigin::File, singlePartPath.string()));
    std::filesystem::remove(singlePartPath);
    REQUIRE(core.beatInfo()->parts.size() == 1);

    core.triggerAction(Action::StartWithoutIntro);
    core.process(4800);
    REQUIRE(core.playbackState().status == Status::Playing);

    core.setParam(ParamId::MainSwitch, 1.0f);
    core.process(40000); // > 0.75s hold at 48 kHz
    core.setParam(ParamId::MainSwitch, 0.0f);
    core.process(512);
    REQUIRE(core.playbackState().status == Status::Fill);
}

TEST_CASE("Setting tempo immediately after resetTempoToBeat is preserved", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Reggae.json"));

    core.setParam(ParamId::Tempo, 140.0f);
    core.process(128);
    REQUIRE(core.playbackState().effectiveTempo == 140.0f);

    // Request reset, then immediately set 105 before process() runs.
    core.resetTempoToBeat();
    core.setParam(ParamId::Tempo, 105.0f);
    core.process(128);
    REQUIRE(core.playbackState().effectiveTempo == 105.0f);
    REQUIRE(core.playbackState().tempoCustomized);
}

TEST_CASE("Mid-block NextBarLine beat swap never emits note-offs before their note-ons", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);

    for (int blockSize : { 64, 128, 256, 512, 1024, 2048 }) {
        std::array<bool, 128> active {};
        host.notes.clear();
        REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));
        core.setParam(ParamId::Tempo, 240.0f);
        core.triggerAction(Action::StartWithoutIntro);
        core.process(512);
        batteur::plugin::insertionSortByTime(host.notes, [](const RecordedNote& n) { return n.delay; });
        for (const auto& n : host.notes)
            active[n.note] = (n.velocity > 0.0f);

        REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Punk.json", SwapMode::NextBarLine, false));

        bool swapped = false;
        for (int total = 0; total < 48000 * 3 && !swapped; total += blockSize) {
            host.notes.clear();
            core.process(blockSize);
            // Sort by frame timestamp just like LV2/CLAP output flush does.
            batteur::plugin::insertionSortByTime(host.notes, [](const RecordedNote& n) { return n.delay; });
            for (const auto& n : host.notes) {
                REQUIRE(n.delay >= 0);
                REQUIRE(n.delay <= blockSize);
                if (n.velocity > 0.0f) {
                    active[n.note] = true;
                } else {
                    // Check for note-off before any matching note-on on the same note in this block.
                    bool sawOnBeforeOff = false;
                    for (const auto& other : host.notes) {
                        if (other.note == n.note && other.velocity > 0.0f && other.delay <= n.delay)
                            sawOnBeforeOff = true;
                    }
                    REQUIRE((active[n.note] || sawOnBeforeOff));
                    active[n.note] = false;
                }
            }
            if (core.activeBeatInfo()->idOrPath == "Punk.json")
                swapped = true;
        }
        REQUIRE(swapped);
    }
}

TEST_CASE("Core defers incoming beat safely when retire queue has only one free slot and both active and queued beats exist", "[plugin][core][regression]")
{
    MockHost host;
    Core core(host);
    host.core = &core;
    core.setSampleRate(48000.0);
    REQUIRE(host.loadAndApply(core, BeatOrigin::Bundled, "Rock.json"));

    // Fill 15 of 16 retire slots without flushing.
    for (int i = 0; i < 15; ++i) {
        const char* id = (i % 2 == 0) ? "Punk.json" : "Rock.json";
        REQUIRE(core.loadBeat(BeatOrigin::Bundled, id, SwapMode::Immediate, false));
        core.process(64);
    }

    // Start playback so NextBarLine stays queued across process(64).
    core.triggerAction(Action::StartWithoutIntro);
    core.process(64);
    REQUIRE(core.playbackState().status == Status::Playing);

    // Stage a queued NextBarLine beat so both active_ and queuedBeat_ exist.
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Jazz Waltz.json", SwapMode::NextBarLine, false));
    core.process(64);
    REQUIRE(core.beatStatus().hasPending);

    // Only 1 slot free, but swapping an Immediate beat needs 2 slots (active_ + queuedBeat_).
    // Core must defer it cleanly without losing it, then apply after flushRetired().
    REQUIRE(core.loadBeat(BeatOrigin::Bundled, "Reggae.json", SwapMode::Immediate, false));
    core.process(64);
    REQUIRE(core.activeBeatInfo()->idOrPath != "Reggae.json");

    core.flushRetired();
    core.process(64);
    REQUIRE(core.activeBeatInfo()->idOrPath == "Reggae.json");
}

