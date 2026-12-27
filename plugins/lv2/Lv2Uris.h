#pragma once

#include "Lv2UiProtocol.h"
#include <lv2/atom/atom.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/midi/midi.h>
#include <lv2/parameters/parameters.h>
#include <lv2/patch/patch.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>

namespace batteur::lv2 {

inline constexpr const char* kPluginUri = "https://github.com/paulfd/batteur";
inline constexpr const char* kBeatDescriptionUri = "https://github.com/paulfd/batteur:beatDescription";
inline constexpr const char* kBeatNameUri = "https://github.com/paulfd/batteur:beatName";
inline constexpr const char* kPartNameUri = "https://github.com/paulfd/batteur:partName";

struct Uris {
    LV2_URID midiEvent = 0;
    LV2_URID maxBlockLength = 0;
    LV2_URID nominalBlockLength = 0;
    LV2_URID sampleRate = 0;
    LV2_URID atomObject = 0;
    LV2_URID atomChunk = 0;
    LV2_URID atomEventTransfer = 0;
    LV2_URID atomFloat = 0;
    LV2_URID atomDouble = 0;
    LV2_URID atomInt = 0;
    LV2_URID atomUrid = 0;
    LV2_URID atomString = 0;
    LV2_URID atomBool = 0;
    LV2_URID atomPath = 0;
    LV2_URID patchSet = 0;
    LV2_URID patchGet = 0;
    LV2_URID patchProperty = 0;
    LV2_URID patchValue = 0;
    LV2_URID stateChanged = 0;
    LV2_URID timePosition = 0;
    LV2_URID timeBarBeat = 0;
    LV2_URID timeBpm = 0;
    LV2_URID timeSpeed = 0;
    LV2_URID beatDescription = 0;
    LV2_URID beatName = 0;
    LV2_URID partName = 0;
    LV2_URID bundledBeat = 0;
    LV2_URID cancelBeat = 0;
    LV2_URID resetTempo = 0;
    LV2_URID uiActive = 0;
    LV2_URID uiAction = 0;
    LV2_URID uiState = 0;
    LV2_URID uiHits = 0;
    LV2_URID uiBeatInfo = 0;
    LV2_URID uiTempo = 0;

    explicit Uris(LV2_URID_Map* map)
    {
        auto m = [map](const char* uri) { return map->map(map->handle, uri); };
        midiEvent = m(LV2_MIDI__MidiEvent);
        maxBlockLength = m(LV2_BUF_SIZE__maxBlockLength);
        nominalBlockLength = m(LV2_BUF_SIZE__nominalBlockLength);
        sampleRate = m(LV2_PARAMETERS__sampleRate);
        atomObject = m(LV2_ATOM__Object);
        atomChunk = m(LV2_ATOM__Chunk);
        atomEventTransfer = m(LV2_ATOM__eventTransfer);
        atomFloat = m(LV2_ATOM__Float);
        atomDouble = m(LV2_ATOM__Double);
        atomInt = m(LV2_ATOM__Int);
        atomUrid = m(LV2_ATOM__URID);
        atomString = m(LV2_ATOM__String);
        atomBool = m(LV2_ATOM__Bool);
        atomPath = m(LV2_ATOM__Path);
        patchSet = m(LV2_PATCH__Set);
        patchGet = m(LV2_PATCH__Get);
        patchProperty = m(LV2_PATCH__property);
        patchValue = m(LV2_PATCH__value);
        stateChanged = m(LV2_STATE__StateChanged);
        timePosition = m(LV2_TIME__Position);
        timeBarBeat = m(LV2_TIME__barBeat);
        timeBpm = m(LV2_TIME__beatsPerMinute);
        timeSpeed = m(LV2_TIME__speed);
        beatDescription = m(kBeatDescriptionUri);
        beatName = m(kBeatNameUri);
        partName = m(kPartNameUri);
        bundledBeat = m(kBundledBeatUri);
        cancelBeat = m(kCancelBeatUri);
        resetTempo = m(kResetTempoUri);
        uiActive = m(kUiActiveUri);
        uiAction = m(kUiActionUri);
        uiState = m(kUiStateUri);
        uiHits = m(kUiHitsUri);
        uiBeatInfo = m(kUiBeatInfoUri);
        uiTempo = m(kUiTempoUri);
    }
};

} // namespace batteur::lv2
