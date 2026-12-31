#include "ClapPlugin.h"
#include "Ids.h"
#include "Parameters.h"
#include "PresetDiscovery.h"
#include "Types.h"
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <clap/clap.h>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

struct TestHost {
    clap_host clap {};
    clap_host_note_name noteNameExt {};
    clap_host_params paramsExt {};
    clap_host_state stateExt {};
    clap_host_preset_load presetLoadExt {};
    int noteNameChanges = 0;
    int callbacks = 0;
    int presetLoadedCount = 0;
    int presetErrorCount = 0;

    TestHost()
    {
        clap.clap_version = CLAP_VERSION;
        clap.host_data = this;
        clap.name = "batteur-test-host";
        clap.vendor = "batteur";
        clap.url = "";
        clap.version = "1.0";
        clap.get_extension = [](const clap_host* h, const char* id) -> const void* {
            auto* self = static_cast<TestHost*>(h->host_data);
            if (!std::strcmp(id, CLAP_EXT_NOTE_NAME))
                return &self->noteNameExt;

            if (!std::strcmp(id, CLAP_EXT_PARAMS))
                return &self->paramsExt;

            if (!std::strcmp(id, CLAP_EXT_STATE))
                return &self->stateExt;

            if (!std::strcmp(id, CLAP_EXT_PRESET_LOAD))
                return &self->presetLoadExt;

            return nullptr;
        };
        clap.request_restart = [](const clap_host*) {};
        clap.request_process = [](const clap_host*) {};
        clap.request_callback = [](const clap_host* h) {
            ++static_cast<TestHost*>(h->host_data)->callbacks;
        };

        noteNameExt.changed = [](const clap_host* h) {
            ++static_cast<TestHost*>(h->host_data)->noteNameChanges;
        };
        paramsExt.rescan = [](const clap_host*, clap_param_rescan_flags) {};
        paramsExt.clear = [](const clap_host*, clap_id, clap_param_clear_flags) {};
        paramsExt.request_flush = [](const clap_host*) {};
        stateExt.mark_dirty = [](const clap_host*) {};
        presetLoadExt.on_error = [](const clap_host* h, uint32_t, const char*, const char*, int32_t, const char*) {
            ++static_cast<TestHost*>(h->host_data)->presetErrorCount;
        };
        presetLoadExt.loaded = [](const clap_host* h, uint32_t, const char*, const char*) {
            ++static_cast<TestHost*>(h->host_data)->presetLoadedCount;
        };
    }
};

clap_plugin_descriptor makeDescriptor()
{
    return {
        CLAP_VERSION,
        batteur::clap::kPluginId,
        batteur::clap::kPluginName,
        batteur::clap::kVendor,
        batteur::clap::kUrl,
        batteur::clap::kUrl,
        batteur::clap::kSupportUrl,
        "0.1.0",
        batteur::clap::kDescription,
        nullptr
    };
}

struct MemoryStream {
    std::vector<uint8_t> data;
    size_t readPos = 0;

    clap_ostream ostream()
    {
        return { this, [](const clap_ostream* s, const void* buf, uint64_t size) -> int64_t {
                    auto* ms = static_cast<MemoryStream*>(s->ctx);
                    const auto* bytes = static_cast<const uint8_t*>(buf);
                    ms->data.insert(ms->data.end(), bytes, bytes + size);
                    return static_cast<int64_t>(size);
                } };
    }

    clap_istream istream()
    {
        readPos = 0;
        return { this, [](const clap_istream* s, void* buf, uint64_t size) -> int64_t {
                    auto* ms = static_cast<MemoryStream*>(s->ctx);
                    const size_t avail = ms->data.size() - ms->readPos;
                    const size_t toRead = std::min(avail, static_cast<size_t>(size));
                    if (toRead > 0) {
                        std::memcpy(buf, ms->data.data() + ms->readPos, toRead);
                        ms->readPos += toRead;
                    }
                    return static_cast<int64_t>(toRead);
                } };
    }
};

struct EventList {
    std::vector<std::vector<uint8_t>> events;

    void push(const clap_event_header* ev)
    {
        const auto* bytes = reinterpret_cast<const uint8_t*>(ev);
        events.emplace_back(bytes, bytes + ev->size);
    }

    clap_input_events asInput() const
    {
        return {
            const_cast<EventList*>(this),
            [](const clap_input_events* list) -> uint32_t {
                return static_cast<uint32_t>(static_cast<const EventList*>(list->ctx)->events.size());
            },
            [](const clap_input_events* list, uint32_t idx) -> const clap_event_header* {
                return reinterpret_cast<const clap_event_header*>(
                    static_cast<const EventList*>(list->ctx)->events[idx].data());
            }
        };
    }

    clap_output_events asOutput()
    {
        return {
            this,
            [](const clap_output_events* list, const clap_event_header* ev) -> bool {
                static_cast<EventList*>(list->ctx)->push(ev);
                return true;
            }
        };
    }
};

int updateActiveNotes(const EventList& out, std::array<bool, 128>& active)
{
    for (const auto& raw : out.events) {
        const auto* hdr = reinterpret_cast<const clap_event_header*>(raw.data());
        if (hdr->type != CLAP_EVENT_NOTE_ON && hdr->type != CLAP_EVENT_NOTE_OFF)
            continue;

        const auto* note = reinterpret_cast<const clap_event_note*>(raw.data());
        if (note->key < 0 || note->key >= 128)
            continue;

        if (hdr->type == CLAP_EVENT_NOTE_ON && note->velocity > 0.0)
            active[static_cast<size_t>(note->key)] = true;
        else
            active[static_cast<size_t>(note->key)] = false;
    }

    int count = 0;
    for (bool on : active) {
        if (on)
            ++count;
    }
    return count;
}

} // namespace

TEST_CASE("CLAP plugin exposes valid ports, params, note names, and remote controls", "[plugin][clap]")
{
    TestHost host;
    const auto desc = makeDescriptor();
    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    REQUIRE(plugin.init());
    REQUIRE(plugin.notePortsCount(true) == 1);
    REQUIRE(plugin.notePortsCount(false) == 1);

    clap_note_port_info portInfo {};
    REQUIRE(plugin.notePortsInfo(0, true, &portInfo));
    REQUIRE((portInfo.supported_dialects & CLAP_NOTE_DIALECT_CLAP) != 0);
    REQUIRE((portInfo.supported_dialects & CLAP_NOTE_DIALECT_MIDI) != 0);

    // Parameters & valueToText / textToValue round-trips
    const uint32_t count = plugin.paramsCount();
    REQUIRE(count == batteur::clap::kClapParamCount);
    for (uint32_t i = 0; i < count; ++i) {
        clap_param_info info {};
        REQUIRE(plugin.paramsInfo(i, &info));
        double val = 0.0;
        REQUIRE(plugin.paramsValue(info.id, &val));
        REQUIRE(val == info.default_value);

        char text[128] {};
        REQUIRE(plugin.paramsValueToText(info.id, info.default_value, text, sizeof(text)));
        double parsed = 0.0;
        REQUIRE(plugin.paramsTextToValue(info.id, text, &parsed));
        REQUIRE(parsed == info.default_value);
    }

    // Note names include trigger keyswitches and drum notes with no duplicates
    const uint32_t nnCount = plugin.noteNameCount();
    REQUIRE(nnCount > 9);
    std::array<bool, 128> seenKeys {};
    int triggerCount = 0;
    for (uint32_t i = 0; i < nnCount; ++i) {
        clap_note_name nn {};
        REQUIRE(plugin.noteNameGet(i, &nn));
        REQUIRE(nn.key >= 0);
        REQUIRE(nn.key < 128);
        REQUIRE(!seenKeys[static_cast<size_t>(nn.key)]);
        seenKeys[static_cast<size_t>(nn.key)] = true;
        if (nn.key >= batteur::plugin::kFirstTriggerNote && nn.key <= batteur::plugin::kLastTriggerNote)
            ++triggerCount;
    }
    REQUIRE(triggerCount == (batteur::plugin::kLastTriggerNote - batteur::plugin::kFirstTriggerNote + 1));
    clap_note_name nn0 {};
    REQUIRE(plugin.noteNameGet(0, &nn0));
    REQUIRE(nn0.key == batteur::plugin::kFirstTriggerNote);

    // Remote controls
    REQUIRE(plugin.remoteControlsPageCount() == 3);
    clap_remote_controls_page page {};
    REQUIRE(plugin.remoteControlsPageGet(0, &page));
    REQUIRE(page.param_ids[0] == batteur::clap::kParamMainSwitch);
    REQUIRE(plugin.remoteControlsPageGet(2, &page));
    REQUIRE(page.param_ids[0] == batteur::clap::kParamBusyness);
    REQUIRE(!plugin.remoteControlsPageGet(3, &page));
}

TEST_CASE("CLAP feel parameters are apart from the triggers, and saved with the session", "[plugin][clap]")
{
    using batteur::plugin::ParamId;
    TestHost host;
    const auto desc = makeDescriptor();
    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    REQUIRE(plugin.init());

    // From the editor, and back to the host
    const auto valueOf = [&](batteur::clap::ClapPlugin& from, clap_id id) {
        double value = -2.0;
        REQUIRE(from.paramsValue(id, &value));
        return value;
    };
    plugin.setParam(ParamId::Busyness, 0.5f);
    plugin.setParam(ParamId::Intensity, -0.25f);
    plugin.setParam(ParamId::Tightness, 2.0f);
    REQUIRE(valueOf(plugin, 15) == 0.5);
    REQUIRE(valueOf(plugin, 16) == -0.25);
    REQUIRE(valueOf(plugin, 17) == 1.0);
    for (clap_id trigger = batteur::clap::kParamTriggerStart; trigger <= batteur::clap::kParamTriggerStopNow; ++trigger)
        REQUIRE(valueOf(plugin, trigger) == 0.0);

    EventList in;
    EventList out;
    const auto inList = in.asInput();
    auto outList = out.asOutput();
    plugin.paramsFlush(&inList, &outList);
    std::vector<clap_id> told;
    for (const auto& raw : out.events) {
        const auto* header = reinterpret_cast<const clap_event_header*>(raw.data());
        if (header->type == CLAP_EVENT_PARAM_VALUE)
            told.push_back(reinterpret_cast<const clap_event_param_value*>(header)->param_id);
    }
    REQUIRE(std::count(told.begin(), told.end(), 15u) == 1);
    REQUIRE(std::count(told.begin(), told.end(), 17u) == 1);

    char text[64] {};
    REQUIRE(plugin.paramsValueToText(16, -0.25, text, sizeof(text)));
    REQUIRE(std::string(text) == "-25%");
    double parsed = 0.0;
    REQUIRE(plugin.paramsTextToValue(16, text, &parsed));
    REQUIRE(parsed == -0.25);
    REQUIRE(plugin.paramsValueToText(16, 0.0, text, sizeof(text)));
    REQUIRE(std::string(text) == "As written");

    MemoryStream stream;
    auto os = stream.ostream();
    REQUIRE(plugin.stateSave(&os));
    batteur::clap::ClapPlugin restored(&desc, &host.clap);
    REQUIRE(restored.init());
    auto is = stream.istream();
    REQUIRE(restored.stateLoad(&is));
    REQUIRE(restored.paramValue(ParamId::Busyness) == 0.5f);
    REQUIRE(restored.paramValue(ParamId::Intensity) == -0.25f);
    REQUIRE(restored.paramValue(ParamId::Tightness) == 1.0f);
}

TEST_CASE("CLAP preset discovery lists all bundled beats and loads them", "[plugin][clap]")
{
    struct Indexed {
        std::vector<std::string> filetypes;
        std::vector<std::string> soundpacks;
        std::vector<std::string> presetIds;
    } indexed;

    clap_preset_discovery_indexer indexer {};
    indexer.clap_version = CLAP_VERSION;
    indexer.indexer_data = &indexed;
    indexer.declare_filetype = [](const clap_preset_discovery_indexer* idx, const clap_preset_discovery_filetype* ft) -> bool {
        static_cast<Indexed*>(idx->indexer_data)->filetypes.emplace_back(ft->file_extension);
        return true;
    };
    indexer.declare_location = [](const clap_preset_discovery_indexer*, const clap_preset_discovery_location*) -> bool {
        return true;
    };
    indexer.declare_soundpack = [](const clap_preset_discovery_indexer* idx, const clap_preset_discovery_soundpack* sp) -> bool {
        static_cast<Indexed*>(idx->indexer_data)->soundpacks.emplace_back(sp->id);
        return true;
    };

    const auto& factory = batteur::clap::kPresetDiscoveryFactory;
    REQUIRE(factory.count(&factory) == 1);
    const auto* pd = factory.get_descriptor(&factory, 0);
    REQUIRE(pd != nullptr);

    const auto* provider = factory.create(&factory, &indexer, pd->id);
    REQUIRE(provider != nullptr);
    REQUIRE(provider->init(provider));
    REQUIRE(indexed.filetypes.size() == 3);
    REQUIRE(!indexed.soundpacks.empty());

    clap_preset_discovery_metadata_receiver receiver {};
    receiver.receiver_data = &indexed;
    receiver.begin_preset = [](const clap_preset_discovery_metadata_receiver* r, const char*, const char* loadKey) -> bool {
        if (loadKey)
            static_cast<Indexed*>(r->receiver_data)->presetIds.emplace_back(loadKey);

        return true;
    };
    receiver.add_plugin_id = [](const clap_preset_discovery_metadata_receiver*, const clap_universal_plugin_id*) {};
    receiver.set_soundpack_id = [](const clap_preset_discovery_metadata_receiver*, const char*) {};
    receiver.add_creator = [](const clap_preset_discovery_metadata_receiver*, const char*) {};
    receiver.add_feature = [](const clap_preset_discovery_metadata_receiver*, const char*) {};
    receiver.set_description = [](const clap_preset_discovery_metadata_receiver*, const char*) {};

    REQUIRE(provider->get_metadata(provider, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, &receiver));
    REQUIRE(indexed.presetIds.size() >= 16);
    provider->destroy(provider);

    // Load discovered presets into plugin
    TestHost host;
    const auto desc = makeDescriptor();
    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    REQUIRE(plugin.init());

    REQUIRE(plugin.presetLoadFromLocation(CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, indexed.presetIds.front().c_str()));
    REQUIRE(!plugin.presetLoadFromLocation(CLAP_PRESET_DISCOVERY_LOCATION_FILE, "/nonexistent/beat.json", nullptr));

    // Bug #11: Overlong path fails cleanly without throwing
    const std::string longPath(5000, 'z');
    REQUIRE(!plugin.presetLoadFromLocation(CLAP_PRESET_DISCOVERY_LOCATION_FILE, longPath.c_str(), nullptr));
}

TEST_CASE("CLAP state round-trip and process generation + passthrough", "[plugin][clap]")
{
    TestHost host;
    const auto desc = makeDescriptor();

    MemoryStream stream;
    {
        batteur::clap::ClapPlugin plugin(&desc, &host.clap);
        const clap_plugin* cp = plugin.clapPlugin();
        REQUIRE(cp->init(cp));
        REQUIRE(cp->activate(cp, 48000.0, 64, 512));
        REQUIRE(cp->start_processing(cp));

        EventList in;
        EventList out;

        clap_event_param_value tempoEv {};
        tempoEv.header.size = sizeof(tempoEv);
        tempoEv.header.time = 0;
        tempoEv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        tempoEv.header.type = CLAP_EVENT_PARAM_VALUE;
        tempoEv.param_id = batteur::clap::kParamTempo;
        tempoEv.value = 138.0;
        in.push(&tempoEv.header);

        clap_event_note noteEv {};
        noteEv.header.size = sizeof(noteEv);
        noteEv.header.time = 0;
        noteEv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        noteEv.header.type = CLAP_EVENT_NOTE_ON;
        noteEv.key = 60; // non-trigger note -> passthrough
        noteEv.channel = 0;
        noteEv.velocity = 0.8;
        noteEv.note_id = 42;
        in.push(&noteEv.header);

        clap_event_transport transport {};
        transport.flags = CLAP_TRANSPORT_IS_PLAYING | CLAP_TRANSPORT_HAS_TEMPO;
        transport.tempo = 138.0;

        clap_process proc {};
        proc.frames_count = 4096;
        proc.transport = &transport;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;

        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);

        bool sawPassthrough = false;
        int generatedNotes = 0;
        for (const auto& raw : out.events) {
            const auto* ev = reinterpret_cast<const clap_event_note*>(raw.data());
            if (ev->header.type == CLAP_EVENT_NOTE_ON) {
                if (ev->key == 60 && ev->note_id == 42)
                    sawPassthrough = true;
                else
                    ++generatedNotes;
            }
        }
        REQUIRE(sawPassthrough);
        REQUIRE(generatedNotes > 0);

        auto ostream = stream.ostream();
        REQUIRE(plugin.stateSave(&ostream));
        cp->stop_processing(cp);
        cp->deactivate(cp);
    }

    // Corrupt/empty state rejected gracefully
    {
        batteur::clap::ClapPlugin plugin(&desc, &host.clap);
        REQUIRE(plugin.init());
        MemoryStream empty;
        auto es = empty.istream();
        REQUIRE(!plugin.stateLoad(&es));

        auto is = stream.istream();
        REQUIRE(plugin.stateLoad(&is));
        double tempo = 0.0;
        REQUIRE(plugin.paramsValue(batteur::clap::kParamTempo, &tempo));
        REQUIRE(tempo == 138.0);
    }
}

TEST_CASE("CLAP stateLoad with Trigger Start enabled does not start playback", "[plugin][clap][regression]")
{
    TestHost host;
    const auto desc = makeDescriptor();
    MemoryStream saved;

    {
        batteur::clap::ClapPlugin plugin(&desc, &host.clap);
        const clap_plugin* cp = plugin.clapPlugin();
        REQUIRE(cp->init(cp));
        REQUIRE(cp->activate(cp, 48000.0, 64, 512));
        REQUIRE(cp->start_processing(cp));

        EventList in;
        EventList out;
        clap_event_param_value pv {};
        pv.header.size = sizeof(pv);
        pv.header.time = 0;
        pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        pv.header.type = CLAP_EVENT_PARAM_VALUE;
        pv.param_id = batteur::clap::kParamTriggerStart;
        pv.value = 1.0;
        in.push(&pv.header);

        clap_process proc {};
        proc.frames_count = 64;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;
        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);

        auto os = saved.ostream();
        REQUIRE(plugin.stateSave(&os));
        cp->stop_processing(cp);
        cp->deactivate(cp);
    }

    {
        batteur::clap::ClapPlugin plugin(&desc, &host.clap);
        const clap_plugin* cp = plugin.clapPlugin();
        REQUIRE(cp->init(cp));
        auto is = saved.istream();
        REQUIRE(plugin.stateLoad(&is));

        REQUIRE(cp->activate(cp, 48000.0, 64, 512));
        REQUIRE(cp->start_processing(cp));

        EventList in;
        EventList out;
        clap_process proc {};
        proc.frames_count = 4096;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;
        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);

        int noteOns = 0;
        for (const auto& raw : out.events) {
            const auto* ev = reinterpret_cast<const clap_event_note*>(raw.data());
            if (ev->header.type == CLAP_EVENT_NOTE_ON)
                ++noteOns;
        }
        REQUIRE(noteOns == 0);

        cp->stop_processing(cp);
        cp->deactivate(cp);
    }
}

TEST_CASE("CLAP reset resumes playback when transport stays playing", "[plugin][clap][regression]")
{
    TestHost host;
    const auto desc = makeDescriptor();
    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    const clap_plugin* cp = plugin.clapPlugin();
    REQUIRE(cp->init(cp));
    REQUIRE(cp->activate(cp, 48000.0, 64, 512));
    REQUIRE(cp->start_processing(cp));

    EventList in;
    EventList out;
    clap_event_transport transport {};
    transport.flags = CLAP_TRANSPORT_IS_PLAYING | CLAP_TRANSPORT_HAS_TEMPO;
    transport.tempo = 120.0;

    auto runBlock = [&](uint32_t frames) {
        out.events.clear();
        clap_process proc {};
        proc.frames_count = frames;
        proc.transport = &transport;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;
        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);
    };

    runBlock(4096);
    cp->reset(cp);

    int noteOnsAfterReset = 0;
    for (int i = 0; i < 4; ++i) {
        runBlock(4096);
        for (const auto& raw : out.events) {
            const auto* ev = reinterpret_cast<const clap_event_note*>(raw.data());
            if (ev->header.type == CLAP_EVENT_NOTE_ON)
                ++noteOnsAfterReset;
        }
    }
    REQUIRE(noteOnsAfterReset > 0);

    cp->stop_processing(cp);
    cp->deactivate(cp);
}

TEST_CASE("CLAP preserves wildcard note-offs, splits blocks accurately, and flushes active notes", "[plugin][clap][regression]")
{
    TestHost host;
    const auto desc = makeDescriptor();
    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    const clap_plugin* cp = plugin.clapPlugin();
    REQUIRE(cp->init(cp));
    REQUIRE(cp->activate(cp, 48000.0, 64, 8192));
    REQUIRE(cp->start_processing(cp));

    // Bug #15a: wildcard note-off (key = -1, channel = -1) preserved
    {
        EventList in;
        EventList out;
        clap_event_note noteOff {};
        noteOff.header.size = sizeof(noteOff);
        noteOff.header.time = 5;
        noteOff.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        noteOff.header.type = CLAP_EVENT_NOTE_OFF;
        noteOff.note_id = -1;
        noteOff.port_index = 0;
        noteOff.channel = -1;
        noteOff.key = -1;
        noteOff.velocity = 0.0;
        in.push(&noteOff.header);

        clap_process proc {};
        proc.frames_count = 64;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;
        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);
        REQUIRE(out.events.size() == 1);
        const auto* outEv = reinterpret_cast<const clap_event_note*>(out.events[0].data());
        REQUIRE(outEv->header.type == CLAP_EVENT_NOTE_OFF);
        REQUIRE(outEv->channel == -1);
        REQUIRE(outEv->key == -1);
    }

    // Bug #13: trigger at frame 3000 produces no drum notes before frame 3000
    {
        EventList in;
        EventList out;
        clap_event_note trig {};
        trig.header.size = sizeof(trig);
        trig.header.time = 3000;
        trig.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        trig.header.type = CLAP_EVENT_NOTE_ON;
        trig.note_id = -1;
        trig.port_index = 0;
        trig.channel = 0;
        trig.key = batteur::plugin::kTriggerStartNoIntro;
        trig.velocity = 0.8;
        in.push(&trig.header);

        clap_process proc {};
        proc.frames_count = 6000;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;
        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);

        bool sawEarly = false;
        int atOrAfter3000 = 0;
        for (const auto& raw : out.events) {
            const auto* ev = reinterpret_cast<const clap_event_note*>(raw.data());
            if (ev->header.type == CLAP_EVENT_NOTE_ON) {
                if (ev->header.time < 3000)
                    sawEarly = true;
                else
                    ++atOrAfter3000;
            }
        }
        REQUIRE(!sawEarly);
        REQUIRE(atOrAfter3000 > 0);
    }

    // Bug #2: Restoring a missing beat file preserves its path on the next save
    {
        batteur::clap::ClapPlugin plugin(&desc, &host.clap);
        const clap_plugin* cp = plugin.clapPlugin();
        REQUIRE(cp->init(cp));

        const std::string missingPath = "/nonexistent/unplugged-drive.json";
        const std::string json = R"({"version":1,"origin":"file","beat":")" + missingPath + R"(","params":{}})";
        MemoryStream inStream;
        inStream.data.assign(json.begin(), json.end());
        auto is = inStream.istream();
        REQUIRE(plugin.stateLoad(&is));

        MemoryStream outStream;
        auto os = outStream.ostream();
        REQUIRE(plugin.stateSave(&os));
        const std::string savedJson(outStream.data.begin(), outStream.data.end());
        REQUIRE(savedJson.find(missingPath) != std::string::npos);
        REQUIRE(savedJson.find("\"file\"") != std::string::npos);
    }

    // Bug #3 & #8: transport stop and reset() flush all active notes
    {
        cp->reset(cp);
        std::array<bool, 128> active {};
        EventList in;
        EventList out;
        clap_event_transport transport {};
        transport.flags = CLAP_TRANSPORT_IS_PLAYING | CLAP_TRANSPORT_HAS_TEMPO;
        transport.tempo = 120.0;

        auto runBlock = [&](uint32_t frames) {
            out.events.clear();
            clap_process proc {};
            proc.frames_count = frames;
            proc.transport = &transport;
            const auto inList = in.asInput();
            auto outList = out.asOutput();
            proc.in_events = &inList;
            proc.out_events = &outList;
            REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);
            return updateActiveNotes(out, active);
        };

        int activeCount = 0;
        for (int i = 0; i < 40 && activeCount == 0; ++i)
            activeCount = runBlock(64);

        REQUIRE(activeCount > 0);
        transport.flags = CLAP_TRANSPORT_HAS_TEMPO;
        REQUIRE(runBlock(64) == 0);

        // Bug #3: reset() note-offs survive into the next process() block
        cp->reset(cp);
        active.fill(false);
        transport.flags = CLAP_TRANSPORT_IS_PLAYING | CLAP_TRANSPORT_HAS_TEMPO;
        activeCount = 0;
        for (int i = 0; i < 40 && activeCount == 0; ++i)
            activeCount = runBlock(64);

        REQUIRE(activeCount > 0);
        cp->reset(cp);
        transport.flags = CLAP_TRANSPORT_HAS_TEMPO;
        REQUIRE(runBlock(64) == 0);
    }

    cp->stop_processing(cp);
    cp->deactivate(cp);
}

TEST_CASE("CLAP concurrent process, preset loading, and state save/load", "[plugin][clap][stress]")
{
    TestHost host;
    const auto desc = makeDescriptor();

    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    const clap_plugin* cp = plugin.clapPlugin();
    REQUIRE(cp->init(cp));
    REQUIRE(cp->activate(cp, 48000.0, 64, 512));
    REQUIRE(cp->start_processing(cp));

    MemoryStream seedState;
    {
        auto os = seedState.ostream();
        REQUIRE(plugin.stateSave(&os));
    }

    std::atomic<bool> done { false };
    std::thread audioThread([&]() {
        EventList in;
        EventList out;
        clap_event_transport transport {};
        transport.flags = CLAP_TRANSPORT_IS_PLAYING | CLAP_TRANSPORT_HAS_TEMPO;
        transport.tempo = 126.0;
        for (int i = 0; i < 300; ++i) {
            out.events.clear();
            clap_process proc {};
            proc.frames_count = 256;
            proc.transport = &transport;
            const auto inList = in.asInput();
            auto outList = out.asOutput();
            proc.in_events = &inList;
            proc.out_events = &outList;
            cp->process(cp, &proc);
        }
        done.store(true, std::memory_order_release);
    });

    std::thread mainThread([&]() {
        int iter = 0;
        while (!done.load(std::memory_order_acquire)) {
            const char* id = (iter % 2 == 0) ? "Rock.json" : "Jazz Swing.json";
            plugin.presetLoadFromLocation(CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, id);
            MemoryStream st;
            auto os = st.ostream();
            plugin.stateSave(&os);
            if (iter % 3 == 0) {
                auto is = seedState.istream();
                plugin.stateLoad(&is);
            }
            plugin.onMainThread();
            ++iter;
            std::this_thread::yield();
        }
    });

    audioThread.join();
    mainThread.join();
    plugin.onMainThread();
    cp->stop_processing(cp);
    cp->deactivate(cp);
}

TEST_CASE("CLAP EditorHost emits param gestures, handles bar-line swap/cancel, resetTempoToBeat, and drainHits", "[plugin][clap]")
{
    TestHost host;
    const auto desc = makeDescriptor();
    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    const clap_plugin* cp = plugin.clapPlugin();
    REQUIRE(cp->init(cp));
    REQUIRE(cp->activate(cp, 48000.0, 64, 4096));
    REQUIRE(cp->start_processing(cp));

    REQUIRE(!plugin.isStandalone());
    REQUIRE(plugin.hasParam(batteur::plugin::ParamId::Tempo));
    REQUIRE(plugin.hasParam(batteur::plugin::ParamId::MainSwitch));
    REQUIRE(plugin.bundledBeats().size() >= 16);

    // Parameter gesture emitted as begin/value/end in out_events
    plugin.beginEdit(batteur::plugin::ParamId::Tempo);
    plugin.setParam(batteur::plugin::ParamId::Tempo, 150.0f);
    plugin.endEdit(batteur::plugin::ParamId::Tempo);

    EventList in;
    EventList out;
    auto runBlock = [&](uint32_t frames) {
        out.events.clear();
        clap_process proc {};
        proc.frames_count = frames;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;
        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);
    };

    runBlock(256);
    bool sawBegin = false;
    bool sawValue = false;
    bool sawEnd = false;
    for (const auto& raw : out.events) {
        const auto* hdr = reinterpret_cast<const clap_event_header*>(raw.data());
        if (hdr->type == CLAP_EVENT_PARAM_GESTURE_BEGIN) {
            sawBegin = true;
        } else if (hdr->type == CLAP_EVENT_PARAM_GESTURE_END) {
            sawEnd = true;
        } else if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
            const auto* pv = reinterpret_cast<const clap_event_param_value*>(raw.data());
            if (pv->param_id == batteur::clap::kParamTempo && pv->value == 150.0)
                sawValue = true;
        }
    }
    REQUIRE(sawBegin);
    REQUIRE(sawValue);
    REQUIRE(sawEnd);

    // Start playback and verify hits drain
    plugin.triggerAction(batteur::plugin::Action::StartWithoutIntro);
    runBlock(4096);
    plugin.onMainThread();
    batteur::plugin::HitEvent hits[64];
    REQUIRE(plugin.drainHits(hits, 64) > 0);

    // Queue next beat on bar line then cancel
    plugin.setParam(batteur::plugin::ParamId::Tempo, 60.0f);
    runBlock(512);
    const std::string activeBefore = plugin.beatStatus().idOrPath;
    const std::string candidate = (activeBefore == "Punk.json") ? "Jazz Waltz.json" : "Punk.json";
    plugin.loadBundledBeat(candidate);
    runBlock(512);
    REQUIRE(plugin.beatStatus().hasPending);
    REQUIRE(plugin.beatStatus().pendingIdOrPath == candidate);

    plugin.cancelPendingBeat();
    runBlock(512);
    REQUIRE(!plugin.beatStatus().hasPending);
    REQUIRE(plugin.beatStatus().idOrPath == activeBefore);

    // Reset tempo returns to beat tempo
    plugin.resetTempoToBeat();
    runBlock(512);
    REQUIRE(!plugin.playbackState().tempoCustomized);

    // Stopped load applies immediately
    plugin.triggerAction(batteur::plugin::Action::AllOff);
    runBlock(256);
    REQUIRE(plugin.playbackState().status == batteur::plugin::Status::Stopped);
    plugin.loadBundledBeat(candidate);
    runBlock(256);
    REQUIRE(plugin.beatStatus().idOrPath == candidate);

    cp->stop_processing(cp);
    cp->deactivate(cp);
}

TEST_CASE("CLAP beat selection updates Tempo parameter and survives state reload with sync off", "[plugin][clap][regression]")
{
    TestHost host;
    const auto desc = makeDescriptor();
    batteur::clap::ClapPlugin plugin(&desc, &host.clap);
    const clap_plugin* cp = plugin.clapPlugin();
    REQUIRE(cp->init(cp));
    REQUIRE(cp->activate(cp, 48000.0, 64, 1024));
    REQUIRE(cp->start_processing(cp));

    plugin.setParam(batteur::plugin::ParamId::TempoSync, 0.0f);
    plugin.setParam(batteur::plugin::ParamId::TransportSync, 0.0f);

    EventList in;
    EventList out;
    auto runBlock = [&](uint32_t frames) {
        out.events.clear();
        clap_process proc {};
        proc.frames_count = frames;
        const auto inList = in.asInput();
        auto outList = out.asOutput();
        proc.in_events = &inList;
        proc.out_events = &outList;
        REQUIRE(cp->process(cp, &proc) == CLAP_PROCESS_CONTINUE);
    };
    runBlock(256);

    // Reggae is 78 BPM; picking it while stopped adopts 78 and updates kParamTempo.
    plugin.loadBundledBeat("Reggae.json");
    runBlock(256);
    bool sawTempo78 = false;
    for (const auto& raw : out.events) {
        const auto* hdr = reinterpret_cast<const clap_event_header*>(raw.data());
        if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
            const auto* pv = reinterpret_cast<const clap_event_param_value*>(raw.data());
            if (pv->param_id == batteur::clap::kParamTempo && pv->value == 78.0)
                sawTempo78 = true;
        }
    }
    REQUIRE(sawTempo78);

    double tempoVal = 0.0;
    REQUIRE(plugin.paramsValue(batteur::clap::kParamTempo, &tempoVal));
    REQUIRE(tempoVal == 78.0);

    // Save and reload into a fresh instance.
    MemoryStream saved;
    auto os = saved.ostream();
    REQUIRE(plugin.stateSave(&os));
    cp->stop_processing(cp);
    cp->deactivate(cp);

    TestHost host2;
    batteur::clap::ClapPlugin restored(&desc, &host2.clap);
    const clap_plugin* cp2 = restored.clapPlugin();
    REQUIRE(cp2->init(cp2));
    auto is = saved.istream();
    REQUIRE(restored.stateLoad(&is));
    REQUIRE(restored.paramsValue(batteur::clap::kParamTempo, &tempoVal));
    REQUIRE(tempoVal == 78.0);
    REQUIRE(restored.playbackState().effectiveTempo == 78.0f);
    REQUIRE(restored.beatStatus().idOrPath == "Reggae.json");
}

