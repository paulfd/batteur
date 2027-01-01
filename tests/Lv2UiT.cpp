#include "Lv2TestHost.h"
#include "Lv2UiBridge.h"
#include <catch2/catch_test_macros.hpp>
#include <cmath>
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
    bridge.loadBundledBeat("Rock.json");
    bridge.requestSnapshot();
    REQUIRE(!ctx.pendingAtoms.empty());
    pump(12, 1024);

    REQUIRE(bridge.beatInfo() != nullptr);
    REQUIRE(!bridge.beatInfo()->parts.empty());
    REQUIRE(!bridge.beatStatus().idOrPath.empty());
    REQUIRE(bridge.bundledBeats().size() >= 16);

    // Begin/end edit emit LV2UI_Touch notifications and update control port
    bridge.beginEdit(batteur::plugin::ParamId::Tempo);
    bridge.setParam(batteur::plugin::ParamId::Tempo, 132.0f);
    bridge.endEdit(batteur::plugin::ParamId::Tempo);
    REQUIRE(inst.control(batteur::lv2::PORT_TEMPO) == 132.0f);
    REQUIRE(ctx.touches.size() == 2);
    REQUIRE(ctx.touches[0].port == batteur::lv2::PORT_TEMPO);
    REQUIRE(ctx.touches[0].grabbed);
    REQUIRE(!ctx.touches[1].grabbed);

    // The feel has its own ports, and the dial gets the loops that it changes
    bridge.setParam(batteur::plugin::ParamId::Busyness, 0.5f);
    REQUIRE(inst.control(19) == 0.5f);
    bridge.setParam(batteur::plugin::ParamId::Intensity, -0.5f);
    REQUIRE(inst.control(20) == -0.5f);
    bridge.setParam(batteur::plugin::ParamId::Tightness, 0.25f);
    REQUIRE(inst.control(21) == 0.25f);
    const auto& loops = bridge.beatInfo()->loops;
    REQUIRE(loops.size() == bridge.beatInfo()->parts.size());
    REQUIRE(loops[0].totalBars > 1);
    bool hasAdded = false;
    bool hasReach = false;
    for (const auto& note : loops[0]) {
        hasAdded = hasAdded || (note.busyness > 0.0f && std::isfinite(note.fastestSpeed));
        hasReach = hasReach || note.looseShift > 0.0;
        if (note.busyness <= 0.0f)
            REQUIRE(std::isinf(note.fastestSpeed));
    }
    REQUIRE(hasAdded);
    REQUIRE(hasReach);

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

TEST_CASE("Lv2UiBridge syncs adopted beat tempo and persists bundled beat state", "[plugin][lv2][ui][regression]")
{
    lv2test::Module module(BATTEUR_LV2_PLUGIN_PATH);
    REQUIRE(module.valid());
    const LV2_Descriptor* desc = module.descriptor(0);
    REQUIRE(desc != nullptr);

    lv2test::Instance inst(desc, 48000.0, ".");
    REQUIRE(inst.valid());
    inst.control(batteur::lv2::PORT_TEMPO_SYNC) = 0.0f;
    inst.control(batteur::lv2::PORT_TEMPO) = 120.0f;

    struct BridgeCtx {
        lv2test::Instance* inst = nullptr;
        std::vector<std::vector<uint8_t>> pendingAtoms;
    } ctx;
    ctx.inst = &inst;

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

    batteur::lv2::Lv2UiBridge bridge(inst.urids().mapFeature(), writeFn, &ctx);
    const uint32_t transferFormat = inst.urids().map(LV2_ATOM__eventTransfer);
    auto pump = [&](int blocks = 8, uint32_t frames = 512) {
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

    bridge.setUiActive(true);
    bridge.portEvent(batteur::lv2::PORT_TEMPO_SYNC, sizeof(float), 0, &inst.control(batteur::lv2::PORT_TEMPO_SYNC));
    bridge.portEvent(batteur::lv2::PORT_TEMPO, sizeof(float), 0, &inst.control(batteur::lv2::PORT_TEMPO));
    bridge.loadBundledBeat("Reggae.json");
    pump(10, 512);

    // Adopting Reggae (78 BPM) updates PORT_TEMPO and bridge effectiveTempo.
    REQUIRE(bridge.playbackState().effectiveTempo == 78.0f);
    REQUIRE(inst.control(batteur::lv2::PORT_TEMPO) == 78.0f);

    // Setting tempo back to 120 works even though the port previously started at 120.
    bridge.setParam(batteur::plugin::ParamId::Tempo, 120.0f);
    pump(4, 512);
    REQUIRE(bridge.playbackState().effectiveTempo == 120.0f);
    REQUIRE(inst.control(batteur::lv2::PORT_TEMPO) == 120.0f);

    // Save LV2 state and restore into a fresh instance; Reggae.json must come back.
    lv2test::StateStore saved;
    REQUIRE(inst.saveState(saved) == LV2_STATE_SUCCESS);

    lv2test::Instance restored(desc, 48000.0, ".");
    REQUIRE(restored.valid());
    REQUIRE(restored.restoreState(saved) == LV2_STATE_SUCCESS);
    restored.run(256);
    restored.worker().drainSync();
    restored.run(256);
    REQUIRE(restored.control(batteur::lv2::PORT_PART_TOTAL) >= 1.0f);

    // Verify restored beat name is Reggae via patch:Get
    restored.sendPatchGet();
    restored.run(256);
    bool sawReggae = false;
    const LV2_URID patchSetUrid = restored.urids().map(LV2_PATCH__Set);
    const LV2_URID beatNameUrid = restored.urids().map(batteur::lv2::kBeatNameUri);
    const LV2_URID patchPropUrid = restored.urids().map(LV2_PATCH__property);
    const LV2_URID patchValUrid = restored.urids().map(LV2_PATCH__value);
    LV2_ATOM_SEQUENCE_FOREACH(restored.outputSequence(), ev)
    {
        if (ev->body.type != restored.urids().map(LV2_ATOM__Object))
            continue;

        const auto* obj = reinterpret_cast<const LV2_Atom_Object*>(&ev->body);
        if (obj->body.otype != patchSetUrid)
            continue;

        const LV2_Atom_URID* prop = nullptr;
        const LV2_Atom* val = nullptr;
        lv2_atom_object_get(obj, patchPropUrid, &prop, patchValUrid, &val, 0);
        if (prop && prop->body == beatNameUrid && val) {
            const char* name = static_cast<const char*>(LV2_ATOM_BODY_CONST(val));
            if (name && std::string(name).find("Reggae") != std::string::npos)
                sawReggae = true;
        }
    }
    REQUIRE(sawReggae);
}
