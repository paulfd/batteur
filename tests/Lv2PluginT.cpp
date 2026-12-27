#include "Lv2TestHost.h"
#include "Lv2Uris.h"
#include "Types.h"
#include <cstdlib>
#include <iostream>
#include <string>

#define CHECK(cond)                                                                          \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "FAIL at " << __FILE__ << ":" << __LINE__ << ": " << #cond << "\n"; \
            return 1;                                                                        \
        }                                                                                    \
    } while (0)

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

        // Regression test: loading a beat from empty initial path must succeed
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, beatPath);
        inst.run(256);
        inst.worker().drainSync();
        inst.run(256);

        bool sawBeatName = false;
        bool sawPartName = false;
        bool sawStateChanged = false;
        const LV2_URID patchSetUrid = inst.urids().map(LV2_PATCH__Set);
        const LV2_URID patchPropUrid = inst.urids().map(LV2_PATCH__property);
        const LV2_URID stateChangedUrid = inst.urids().map(LV2_STATE__StateChanged);
        const LV2_URID beatNameUrid = inst.urids().map(batteur::lv2::kBeatNameUri);
        const LV2_URID partNameUrid = inst.urids().map(batteur::lv2::kPartNameUri);
        const LV2_URID midiUrid = inst.urids().map(LV2_MIDI__MidiEvent);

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

        // Invalid beat triggers error popup on MOD HMI
        inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, "/nonexistent/beat.json");
        inst.run(256);
        inst.worker().drainSync();
        {
            std::lock_guard<std::mutex> lock(inst.hmiMutex);
            CHECK(!inst.lastPopup.empty());
        }

        inst.hmiIface()->unaddressed(inst.handle(), batteur::lv2::PORT_MAIN);
    }

    // 3. Restore state into a fresh instance
    {
        lv2test::Instance inst(desc, 48000.0, ".", true, false);
        CHECK(inst.valid());
        CHECK(inst.restoreState(savedState, true) == LV2_STATE_SUCCESS);
        inst.run(256);
        inst.worker().drainSync();
        inst.run(256);
        CHECK(inst.control(batteur::lv2::PORT_PART_TOTAL) >= 1.0f);
    }

    std::cout << "lv2_plugin_test passed\n";
    return 0;
}
