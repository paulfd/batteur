#include "Lv2TestHost.h"
#include "Lv2UiBridge.h"
#include <catch2/catch_test_macros.hpp>
#include <lv2/atom/util.h>
#include <vector>

TEST_CASE("Lv2UiBridge round-trips state, beat info, hits, actions, and touch with Lv2Plugin", "[plugin][lv2][ui]")
{
    REQUIRE(BATTEUR_LV2_PLUGIN_PATH != nullptr);
    lv2test::Module module(BATTEUR_LV2_PLUGIN_PATH);
    REQUIRE(module.valid());
    const LV2_Descriptor* desc = module.descriptor(0);
    REQUIRE(desc != nullptr);

    lv2test::Instance inst(desc, 48000.0, ".");
    REQUIRE(inst.valid());

    struct TouchRecord {
        uint32_t port = 0;
        bool grabbed = false;
    };

    struct BridgeCtx {
        lv2test::Instance* inst = nullptr;
        std::vector<std::vector<uint8_t>> pendingAtoms;
        std::vector<TouchRecord> touches;
    } ctx;
    ctx.inst = &inst;

    const LV2UI_Touch touchIface = {
        &ctx,
        [](LV2UI_Feature_Handle h, uint32_t portIndex, bool grabbed) {
            static_cast<BridgeCtx*>(h)->touches.push_back({ portIndex, grabbed });
        }
    };

    auto writeFn = [](LV2UI_Controller ctrl, uint32_t port, uint32_t size, uint32_t format, const void* buffer) {
        auto* c = static_cast<BridgeCtx*>(ctrl);
        if (format == 0 && size == sizeof(float)) {
            float v = 0.0f;
            std::memcpy(&v, buffer, sizeof(v));
            c->inst->control(port) = v;
        } else if (format == c->inst->urids().map(LV2_ATOM__eventTransfer)) {
            const auto* bytes = static_cast<const uint8_t*>(buffer);
            c->pendingAtoms.emplace_back(bytes, bytes + size);
        }
    };

    batteur::lv2::Lv2UiBridge bridge(inst.urids().mapFeature(), writeFn, &ctx, &touchIface);
    const uint32_t transferFormat = inst.urids().map(LV2_ATOM__eventTransfer);

    auto pump = [&](int blocks = 4, uint32_t frames = 1024) {
        for (int b = 0; b < blocks; ++b) {
            for (const auto& raw : ctx.pendingAtoms) {
                const auto* atom = reinterpret_cast<const LV2_Atom*>(raw.data());
                inst.sendRawAtom(0, atom);
            }
            ctx.pendingAtoms.clear();

            inst.run(frames);
            inst.worker().drainSync();

            const auto* seq = inst.outputSequence();
            LV2_ATOM_SEQUENCE_FOREACH(seq, ev)
            {
                bridge.portEvent(batteur::lv2::PORT_OUT, lv2_atom_total_size(&ev->body), transferFormat, &ev->body);
            }
        }
    };

    // Wait for initial default beat load
    inst.worker().drainSync();
    inst.run(512);
    inst.worker().drainSync();

    // Activate UI, load a bundled beat, and request snapshot -> chunked BeatInfo reassembly + BeatStatus
    bridge.setUiActive(true);
    bridge.loadBundledBeat("Rock Driving.json");
    bridge.requestSnapshot();
    REQUIRE(!ctx.pendingAtoms.empty());
    pump(12, 1024);

    REQUIRE(bridge.beatInfo() != nullptr);
    REQUIRE(!bridge.beatInfo()->parts.empty());
    REQUIRE(!bridge.beatStatus().idOrPath.empty());
    REQUIRE(bridge.bundledBeats().size() >= 40);

    // Begin/end edit emit LV2UI_Touch notifications and update control port
    bridge.beginEdit(batteur::plugin::ParamId::Tempo);
    bridge.setParam(batteur::plugin::ParamId::Tempo, 132.0f);
    bridge.endEdit(batteur::plugin::ParamId::Tempo);
    REQUIRE(inst.control(batteur::lv2::PORT_TEMPO) == 132.0f);
    REQUIRE(ctx.touches.size() == 2);
    REQUIRE(ctx.touches[0].port == batteur::lv2::PORT_TEMPO);
    REQUIRE(ctx.touches[0].grabbed);
    REQUIRE(!ctx.touches[1].grabbed);

    // Start playback and receive state + live hits
    bridge.triggerAction(batteur::plugin::Action::StartWithoutIntro);
    pump(16, 1024);
    REQUIRE(bridge.playbackState().status == batteur::plugin::Status::Playing);

    batteur::plugin::HitEvent hits[64];
    REQUIRE(bridge.drainHits(hits, 64) > 0);

    // Slow tempo so bar-line swap stays pending across pump blocks
    inst.control(batteur::lv2::PORT_TEMPO) = 60.0f;
    pump(2, 512);

    const std::string activeBefore = bridge.beatStatus().idOrPath;
    const std::string nextBeat = (activeBefore == "Jazz Waltz.json") ? "Punk.json" : "Jazz Waltz.json";
    bridge.loadBundledBeat(nextBeat);
    pump(6, 512);
    REQUIRE(bridge.beatStatus().hasPending);
    REQUIRE(bridge.beatStatus().pendingIdOrPath == nextBeat);

    // Cancel pending beat clears pending state without stopping playback
    bridge.cancelPendingBeat();
    pump(6, 512);
    REQUIRE(!bridge.beatStatus().hasPending);
    REQUIRE(bridge.beatStatus().idOrPath == activeBefore);
    REQUIRE(bridge.playbackState().status == batteur::plugin::Status::Playing);

    bridge.setUiActive(false);
    pump(2, 512);
}
