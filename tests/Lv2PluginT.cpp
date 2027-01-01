#include "Lv2TestHost.h"
#include "Lv2Uris.h"
#include "Types.h"
#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(cond)                                                                          \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "FAIL at " << __FILE__ << ":" << __LINE__ << ": " << #cond << "\n"; \
            return 1;                                                                        \
        }                                                                                    \
    } while (0)

namespace {

int countActiveDrumNotes(const LV2_Atom_Sequence* seq, LV2_URID midiUrid, std::array<bool, 128>& active)
{
    LV2_ATOM_SEQUENCE_FOREACH(seq, ev)
    {
        if (ev->body.type != midiUrid || ev->body.size != 3)
            continue;

        const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
        const uint8_t status = static_cast<uint8_t>(msg[0] & 0xF0);
        const uint8_t note = static_cast<uint8_t>(msg[1] & 0x7F);
        if (status == 0x90 && msg[2] > 0)
            active[note] = true;
        else if (status == 0x80 || (status == 0x90 && msg[2] == 0))
            active[note] = false;
    }

    int count = 0;
    for (bool on : active) {
        if (on)
            ++count;
    }
    return count;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::cerr << "Usage: lv2_plugin_test <plugin-binary> <beat-json>\n";
        return 2;
    }

    const std::string binaryPath = argv[1];
    const std::string beatPath = argv[2];

    lv2test::Module mod(binaryPath);
    CHECK(mod.valid());
    const LV2_Descriptor* desc = mod.descriptor(0);
    CHECK(desc != nullptr);
    CHECK(std::string(desc->URI) == batteur::lv2::kPluginUri);
    CHECK(mod.descriptor(1) == nullptr);

    // 1. Instantiate without boundedBlockLength (now optional)
    {
        lv2test::Instance inst(desc, 44100.0, ".", false, false);
        CHECK(inst.valid());
        CHECK(inst.stateIface() != nullptr);
        CHECK(inst.optionsIface() != nullptr);
        CHECK(inst.midnamIface() != nullptr);
        CHECK(inst.displayIface() != nullptr);
        CHECK(inst.hmiIface() != nullptr);

        // options:get returns ERR_UNKNOWN
        LV2_Options_Option opt {};
        CHECK(inst.optionsIface()->get(inst.handle(), &opt) == LV2_OPTIONS_ERR_UNKNOWN);

        // options:set updates sample rate
        float newRate = 48000.0f;
        LV2_Options_Option setOpts[2] = {
            { LV2_OPTIONS_INSTANCE, 0, inst.urids().map(LV2_PARAMETERS__sampleRate), sizeof(float), inst.urids().map(LV2_ATOM__Float), &newRate },
            { LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr }
        };
        CHECK(inst.optionsIface()->set(inst.handle(), setOpts) == LV2_OPTIONS_SUCCESS);
    }

    // 2. Patch set/get, state:StateChanged, playback, MIDI validation
    lv2test::StateStore savedState;
    {
        lv2test::Instance inst(desc, 48000.0, ".", true, false);
        CHECK(inst.valid());

        const LV2_URID patchSetUrid = inst.urids().map(LV2_PATCH__Set);
        const LV2_URID patchPropUrid = inst.urids().map(LV2_PATCH__property);
        const LV2_URID stateChangedUrid = inst.urids().map(LV2_STATE__StateChanged);
        const LV2_URID beatNameUrid = inst.urids().map(batteur::lv2::kBeatNameUri);
        const LV2_URID partNameUrid = inst.urids().map(batteur::lv2::kPartNameUri);
        const LV2_URID midiUrid = inst.urids().map(LV2_MIDI__MidiEvent);

        // Regression test: loading a beat from empty initial path must succeed
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, beatPath);
        inst.run(256);
        inst.worker().drainSync();
        // Bug #14: Midnam immediately reflects loaded beat before next run()
        {
            char* xmlImmediate = inst.midnamIface()->midnam(inst.handle());
            CHECK(xmlImmediate != nullptr);
            const std::string xmlImmStr(xmlImmediate);
            CHECK(xmlImmStr.find("<MIDINameDocument>") != std::string::npos);
            CHECK(xmlImmStr.find("Bass Drum") != std::string::npos || xmlImmStr.find("Snare") != std::string::npos || xmlImmStr.find("Hi-Hat") != std::string::npos);
            inst.midnamIface()->free(xmlImmediate);
        }
        inst.run(256);

        bool sawBeatName = false;
        bool sawPartName = false;
        bool sawStateChanged = false;

        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == inst.urids().map(LV2_ATOM__Object)) {
                const auto* obj = reinterpret_cast<const LV2_Atom_Object*>(&ev->body);
                if (obj->body.otype == stateChangedUrid)
                    sawStateChanged = true;

                if (obj->body.otype == patchSetUrid) {
                    const LV2_Atom_URID* prop = nullptr;
                    lv2_atom_object_get(obj, patchPropUrid, &prop, 0);
                    if (prop && prop->body == beatNameUrid)
                        sawBeatName = true;

                    if (prop && prop->body == partNameUrid)
                        sawPartName = true;
                }
            }
        }
        CHECK(sawBeatName);
        CHECK(sawPartName);
        CHECK(sawStateChanged);
        CHECK(inst.control(batteur::lv2::PORT_PART_TOTAL) >= 1.0f);
        CHECK(inst.midnamUpdates.load() >= 1);

        // patch:Get returns all properties
        inst.sendPatchGet();
        inst.run(256);
        int patchSetCount = 0;
        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == inst.urids().map(LV2_ATOM__Object)) {
                const auto* obj = reinterpret_cast<const LV2_Atom_Object*>(&ev->body);
                if (obj->body.otype == patchSetUrid)
                    ++patchSetCount;
            }
        }
        CHECK(patchSetCount == 3);

        // Check Midnam XML
        char* model = inst.midnamIface()->model(inst.handle());
        char* xml = inst.midnamIface()->midnam(inst.handle());
        CHECK(model != nullptr && std::strlen(model) > 0);
        CHECK(xml != nullptr);
        const std::string xmlStr(xml);
        CHECK(xmlStr.find("<MIDINameDocument>") != std::string::npos);
        CHECK(xmlStr.find(model) != std::string::npos);
        CHECK(xmlStr.find("Trigger: Main Switch") != std::string::npos);
        inst.midnamIface()->free(model);
        inst.midnamIface()->free(xml);

        // Check Inline Display before playing
        auto* surfStopped = inst.displayIface()->render(inst.handle(), 160, 64);
        CHECK(surfStopped != nullptr);
        CHECK(surfStopped->data != nullptr && surfStopped->width > 0 && surfStopped->height > 0);
        CHECK(surfStopped->stride == surfStopped->width * 4);
        const std::vector<uint8_t> stoppedPixels(
            surfStopped->data, surfStopped->data + static_cast<size_t>(surfStopped->stride * surfStopped->height));

        // Check MOD HMI addressing
        int dummyAddr = 1;
        MOD_HMI_AddressingInfo hmiInfo {};
        hmiInfo.caps = static_cast<MOD_HMI_AddressingCapabilities>(
            MOD_HMI_AddressingCapability_LED | MOD_HMI_AddressingCapability_Value | MOD_HMI_AddressingCapability_Indicator);
        inst.hmiIface()->addressed(inst.handle(), batteur::lv2::PORT_MAIN, &dummyAddr, &hmiInfo);
        {
            std::lock_guard<std::mutex> lock(inst.hmiMutex);
            CHECK(inst.lastHmiValue == "Ready");
        }

        // Start playback via MIDI trigger (StartWithoutIntro) + verify passthrough
        inst.sendMidi(0, 0x90, batteur::plugin::kTriggerStartNoIntro, 100);
        inst.sendMidi(10, 0x90, 60, 90); // non-trigger note -> passthrough
        inst.run(4096);

        int noteOns = 0;
        bool sawPassthrough = false;
        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == midiUrid) {
                CHECK(ev->body.size == 3);
                const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
                const uint8_t status = static_cast<uint8_t>(msg[0] & 0xF0);
                if (status == 0x90) {
                    CHECK(msg[2] >= 1 && msg[2] <= 127);
                    CHECK(msg[1] != batteur::plugin::kTriggerStartNoIntro);
                    if (msg[1] == 60)
                        sawPassthrough = true;
                    else
                        ++noteOns;
                } else if (status == 0x80) {
                    CHECK(msg[2] == 0);
                }
            }
        }
        CHECK(sawPassthrough);
        CHECK(noteOns > 0);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Playing));

        // Inline Display changes while playing
        auto* surfPlaying = inst.displayIface()->render(inst.handle(), 160, 64);
        CHECK(surfPlaying != nullptr);
        const std::vector<uint8_t> playingPixels(
            surfPlaying->data, surfPlaying->data + static_cast<size_t>(surfPlaying->stride * surfPlaying->height));
        CHECK(playingPixels != stoppedPixels);

        // HMI updates to green when playing
        inst.worker().drainSync();
        {
            std::lock_guard<std::mutex> lock(inst.hmiMutex);
            CHECK(inst.lastLedColour == MOD_HMI_LED_Colour_Green);
        }

        // HMI stepped-hold feedback: Tier 1 (Blue), Tier 2 (Cyan), and Cancel (Off)
        if (inst.control(batteur::lv2::PORT_PART_TOTAL) >= 3.0f) {
            const float partBeforeHold = inst.control(batteur::lv2::PORT_PART_INDEX);
            const int totalParts = static_cast<int>(inst.control(batteur::lv2::PORT_PART_TOTAL));
            inst.control(batteur::lv2::PORT_MAIN) = 1.0f;
            for (int i = 0; i < 20; ++i)
                inst.run(2048); // 40960 samples (~0.85s at 48 kHz) -> Tier 1

            inst.worker().drainSync();
            {
                std::lock_guard<std::mutex> lock(inst.hmiMutex);
                CHECK(inst.lastLedColour == MOD_HMI_LED_Colour_Blue);
                CHECK(inst.lastLedBlink == MOD_HMI_LED_Blink_Mid);
                CHECK(inst.lastHmiValue.rfind("> 2/", 0) == 0);
            }

            for (int i = 0; i < 24; ++i)
                inst.run(2048); // +1.024s -> Tier 2 (at 120 BPM, step = 1.0s)

            inst.worker().drainSync();
            {
                std::lock_guard<std::mutex> lock(inst.hmiMutex);
                CHECK(inst.lastLedColour == MOD_HMI_LED_Colour_Cyan);
                CHECK(inst.lastLedBlink == MOD_HMI_LED_Blink_Mid);
                CHECK(inst.lastHmiValue.rfind("> 3/", 0) == 0);
            }

            for (int i = 0; i < 24 * (totalParts - 2); ++i)
                inst.run(2048); // advance into Cancel tier (>= totalParts)

            inst.worker().drainSync();
            {
                std::lock_guard<std::mutex> lock(inst.hmiMutex);
                CHECK(inst.lastLedColour == MOD_HMI_LED_Colour_Off);
                CHECK(inst.lastLedBlink == MOD_HMI_LED_Blink_None);
                CHECK(inst.lastHmiValue == "Cancel");
            }

            // Releasing on Cancel stays Playing on the same part and restores green LED
            inst.control(batteur::lv2::PORT_MAIN) = 0.0f;
            inst.run(256);
            inst.worker().drainSync();
            CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Playing));
            CHECK(inst.control(batteur::lv2::PORT_PART_INDEX) == partBeforeHold);
            {
                std::lock_guard<std::mutex> lock(inst.hmiMutex);
                CHECK(inst.lastLedColour == MOD_HMI_LED_Colour_Green);
            }
        }

        // Test transport sync + tempo sync (edge-triggered: play -> stop -> play)
        inst.control(batteur::lv2::PORT_TEMPO_SYNC) = 1.0f;
        inst.control(batteur::lv2::PORT_TRANSPORT_SYNC) = 1.0f;
        inst.sendTimePosition(132.0f, 1.0f);
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Playing));
        inst.sendTimePosition(132.0f, 0.0f);
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Stopped));
        inst.sendTimePosition(132.0f, 1.0f);
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Playing));

        // Save state with mapPath
        CHECK(inst.saveState(savedState, true) == LV2_STATE_SUCCESS);
        CHECK(!savedState.entries.empty());

        // Bug #12: Invalid beat triggers error popup, does NOT overwrite saved path, old beat keeps playing
        const LV2_URID beatDescUrid = inst.urids().map(batteur::lv2::kBeatDescriptionUri);
        const auto goodPathEntry = savedState.entries.at(beatDescUrid).data;
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, "/nonexistent/beat.json");
        inst.run(256);
        inst.worker().drainSync();
        {
            std::lock_guard<std::mutex> lock(inst.hmiMutex);
            CHECK(!inst.lastPopup.empty());
        }
        lv2test::StateStore afterBadLoad;
        CHECK(inst.saveState(afterBadLoad, true) == LV2_STATE_SUCCESS);
        CHECK(afterBadLoad.entries.at(beatDescUrid).data == goodPathEntry);

        // Sending the same bad path again retries (emits another error)
        {
            std::lock_guard<std::mutex> lock(inst.hmiMutex);
            inst.lastPopup.clear();
        }
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, "/nonexistent/beat.json");
        inst.run(256);
        inst.worker().drainSync();
        {
            std::lock_guard<std::mutex> lock(inst.hmiMutex);
            CHECK(!inst.lastPopup.empty());
        }

        // Bug #11: Overlong path fails cleanly without crashing
        const std::string longPath(1900, 'x');
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, longPath);
        inst.run(256);
        inst.worker().drainSync();

        // Bug #6: Quick A -> B -> A change of mind before B loads finishes on A
        const size_t slashPos = beatPath.find_last_of("/\\");
        const std::string beatDir = (slashPos == std::string::npos) ? "." : beatPath.substr(0, slashPos);
        const std::string otherBeatPath = beatDir + "/Jazz Swing.json";
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, otherBeatPath);
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, beatPath);
        inst.run(256);
        inst.worker().drainSync();
        inst.run(256);
        inst.sendPatchGet(batteur::lv2::kBeatDescriptionUri);
        inst.run(256);
        std::string activePathAfterABA;
        const LV2_URID patchValueUrid = inst.urids().map(LV2_PATCH__value);
        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == inst.urids().map(LV2_ATOM__Object)) {
                const auto* obj = reinterpret_cast<const LV2_Atom_Object*>(&ev->body);
                if (obj->body.otype == patchSetUrid) {
                    const LV2_Atom_URID* prop = nullptr;
                    const LV2_Atom* val = nullptr;
                    lv2_atom_object_get(obj, patchPropUrid, &prop, patchValueUrid, &val, 0);
                    if (prop && prop->body == beatDescUrid && val) {
                        const char* s = static_cast<const char*>(LV2_ATOM_BODY_CONST(val));
                        activePathAfterABA.assign(s, strnlen(s, val->size));
                    }
                }
            }
        }
        CHECK(activePathAfterABA == beatPath);

        inst.hmiIface()->unaddressed(inst.handle(), batteur::lv2::PORT_MAIN);
    }

    // 3. Restore state into a fresh instance (Bug #7: restore() does not call schedule_work())
    {
        lv2test::Instance inst(desc, 48000.0, ".", true, false);
        CHECK(inst.valid());
        const int schedulesBefore = inst.worker().scheduleCount();
        CHECK(inst.restoreState(savedState, true) == LV2_STATE_SUCCESS);
        CHECK(inst.worker().scheduleCount() == schedulesBefore);
        inst.run(256);
        CHECK(inst.worker().scheduleCount() > schedulesBefore);
        inst.worker().drainSync();
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_PART_TOTAL) >= 1.0f);
    }

    // 3b. Bug #2: Restoring a missing beat file preserves its path on the next save
    {
        lv2test::Instance inst(desc, 48000.0, ".", true, false);
        CHECK(inst.valid());
        const std::string missingPath = "/nonexistent/unplugged-drive.json";
        lv2test::StateStore missingState;
        const LV2_URID beatDescUrid = inst.urids().map(batteur::lv2::kBeatDescriptionUri);
        missingState.entries[beatDescUrid] = {
            std::vector<uint8_t>(missingPath.begin(), missingPath.end()),
            inst.urids().map(LV2_ATOM__Path),
            LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE
        };
        missingState.entries[beatDescUrid].data.push_back('\0');

        CHECK(inst.restoreState(missingState, true) == LV2_STATE_SUCCESS);
        inst.run(256);
        inst.worker().drainSync();
        inst.run(256);

        lv2test::StateStore resaved;
        CHECK(inst.saveState(resaved, true) == LV2_STATE_SUCCESS);
        CHECK(resaved.entries.count(beatDescUrid) == 1);
        const auto& bytes = resaved.entries.at(beatDescUrid).data;
        const std::string savedStr(reinterpret_cast<const char*>(bytes.data()), strnlen(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        CHECK(savedStr.find(missingPath) != std::string::npos);
    }

    // 4. Bug #2, #3, #8, #13, #15c regression tests
    {
        lv2test::Instance inst(desc, 48000.0, ".", true, false);
        CHECK(inst.valid());
        const LV2_URID midiUrid = inst.urids().map(LV2_MIDI__MidiEvent);

        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, beatPath);
        inst.run(256);
        inst.worker().drainSync();
        inst.run(256);

        // Bug #3: Stray C0 note-off does not start playback
        inst.sendMidi(0, 0x80, batteur::plugin::kTriggerMain, 0);
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Stopped));

        // Bug #2: MIDI C0 hold across blocks with PORT_MAIN == 0 stays held (short press -> fill, long hold -> next)
        inst.control(batteur::lv2::PORT_MAIN) = 0.0f;
        inst.sendMidi(0, 0x90, batteur::plugin::kTriggerMain, 100);
        inst.run(256);
        // Still held: must NOT have started yet
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Stopped));
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Stopped));
        inst.sendMidi(0, 0x80, batteur::plugin::kTriggerMain, 0);
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) != static_cast<float>(batteur::plugin::Status::Stopped));

        // Advance well past hold threshold and intro into Playing
        for (int i = 0; i < 40; ++i)
            inst.run(4800);

        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Playing));

        // Short press C0 across several blocks -> Fill (NOT Ending)
        inst.sendMidi(0, 0x90, batteur::plugin::kTriggerMain, 100);
        for (int i = 0; i < 10; ++i)
            inst.run(512);

        inst.sendMidi(0, 0x80, batteur::plugin::kTriggerMain, 0);
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Fill));

        // Wait past hold threshold, then hold C0 > 0.75s -> Next Part (NOT Fill)
        for (int i = 0; i < 40; ++i)
            inst.run(4800);

        const float partBefore = inst.control(batteur::lv2::PORT_PART_INDEX);
        inst.sendMidi(0, 0x90, batteur::plugin::kTriggerMain, 100);
        for (int i = 0; i < 20; ++i)
            inst.run(2048); // 40960 samples > 0.75s

        inst.sendMidi(0, 0x80, batteur::plugin::kTriggerMain, 0);
        inst.run(256);
        if (inst.control(batteur::lv2::PORT_PART_TOTAL) > 1.0f) {
            CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Next)
                || inst.control(batteur::lv2::PORT_PART_INDEX) != partBefore);
        }

        // Bug #2: MIDI F#0 accent stays held across blocks with PORT_ACCENT == 0
        inst.control(batteur::lv2::PORT_ACCENT) = 0.0f;
        inst.sendMidi(0, 0x90, batteur::plugin::kTriggerAccent, 100);
        inst.run(256);
        bool sawAccentOn = false;
        bool sawAccentOffEarly = false;
        uint8_t accentNote = 0;
        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == midiUrid && ev->body.size == 3) {
                const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
                if ((msg[0] & 0xF0) == 0x90 && msg[2] > 0 && ev->time.frames == 0) {
                    sawAccentOn = true;
                    accentNote = msg[1];
                } else if ((msg[0] & 0xF0) == 0x80 && msg[1] == accentNote && sawAccentOn) {
                    sawAccentOffEarly = true;
                }
            }
        }
        CHECK(sawAccentOn);
        CHECK(!sawAccentOffEarly);
        // Next block with PORT_ACCENT still 0 must NOT release it
        inst.run(256);
        bool sawAccentOffSpurious = false;
        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == midiUrid && ev->body.size == 3) {
                const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
                if ((msg[0] & 0xF0) == 0x80 && msg[1] == accentNote && ev->time.frames == 0)
                    sawAccentOffSpurious = true;
            }
        }
        CHECK(!sawAccentOffSpurious);
        inst.sendMidi(0, 0x80, batteur::plugin::kTriggerAccent, 0);
        inst.run(256);

        // Stop playback before Bug #13 test
        inst.sendMidi(0, 0x90, batteur::plugin::kTriggerAllOff, 100);
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_STATUS) == static_cast<float>(batteur::plugin::Status::Stopped));

        // Bug #13: Trigger at frame 3000 emits NO drum notes before frame 3000
        inst.sendMidi(3000, 0x90, batteur::plugin::kTriggerStartNoIntro, 100);
        inst.run(6000);
        bool sawEarlyDrum = false;
        int notesAtOrAfter3000 = 0;
        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == midiUrid && ev->body.size == 3) {
                const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
                if ((msg[0] & 0xF0) == 0x90 && msg[2] > 0) {
                    if (ev->time.frames < 3000)
                        sawEarlyDrum = true;
                    else
                        ++notesAtOrAfter3000;
                }
            }
        }
        CHECK(!sawEarlyDrum);
        CHECK(notesAtOrAfter3000 > 0);

        // Bug #8: Transport stop flushes all active notes
        std::array<bool, 128> active {};
        inst.control(batteur::lv2::PORT_TRANSPORT_SYNC) = 1.0f;
        inst.sendTimePosition(120.0f, 1.0f);
        inst.run(64);
        countActiveDrumNotes(inst.outputSequence(), midiUrid, active);
        for (int i = 0; i < 40 && countActiveDrumNotes(inst.outputSequence(), midiUrid, active) == 0; ++i)
            inst.run(64);

        inst.sendTimePosition(120.0f, 0.0f);
        inst.run(64);
        CHECK(countActiveDrumNotes(inst.outputSequence(), midiUrid, active) == 0);

        // Bug #15c: SysEx passthrough > 16 bytes comes out intact
        std::vector<uint8_t> sysex(32, 0x01);
        sysex.front() = 0xF0;
        sysex.back() = 0xF7;
        for (size_t i = 1; i + 1 < sysex.size(); ++i)
            sysex[i] = static_cast<uint8_t>(i & 0x7F);

        inst.sendMidiRaw(12, sysex.data(), static_cast<uint32_t>(sysex.size()));
        inst.run(256);
        bool sawSysex = false;
        LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
        {
            if (ev->body.type == midiUrid && ev->body.size == sysex.size()) {
                const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
                CHECK(ev->time.frames == 12);
                CHECK(std::memcmp(msg, sysex.data(), sysex.size()) == 0);
                sawSysex = true;
            }
        }
        CHECK(sawSysex);
    }

    // The feel ports change what plays
    {
        const auto countHits = [&](float busyness) {
            lv2test::Instance inst(desc, 48000.0, ".", true, false);
            const LV2_URID midiUrid = inst.urids().map(LV2_MIDI__MidiEvent);
            inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, beatPath);
            inst.run(256);
            inst.worker().drainSync();
            inst.control(batteur::lv2::PORT_BUSYNESS) = busyness;
            const uint8_t start[3] { 0x90, batteur::plugin::kTriggerStartNoIntro, 100 };
            inst.sendMidiRaw(0, start, sizeof(start));
            int hits = 0;
            for (int block = 0; block < 400; ++block) {
                inst.run(512);
                LV2_ATOM_SEQUENCE_FOREACH(inst.outputSequence(), ev)
                {
                    const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
                    if (ev->body.type == midiUrid && ev->body.size == 3 && (msg[0] & 0xF0) == 0x90 && msg[2] > 0)
                        ++hits;
                }
            }
            return hits;
        };
        const int written = countHits(0.0f);
        CHECK(written > 0);
        CHECK(countHits(1.0f) > written);
        CHECK(countHits(-1.0f) < written);
    }

    std::cout << "lv2_plugin_test passed\n";
    return 0;
}
