#pragma once

#include <clap/id.h>

namespace batteur::clap {

inline constexpr const char* kPluginId = "cc.ferrand.batteur";
inline constexpr const char* kPluginName = "Batteur";
inline constexpr const char* kVendor = "Paul Ferrand";
inline constexpr const char* kUrl = "https://github.com/paulfd/batteur";
inline constexpr const char* kSupportUrl = "https://github.com/paulfd/batteur/issues";
inline constexpr const char* kDescription = "Backing drummer note generator controlled by a single switch or DAW transport.";

inline constexpr const char* kPresetProviderId = "cc.ferrand.batteur.presets";
inline constexpr const char* kPresetProviderName = "Batteur Beats";

/// Stable CLAP parameter IDs. Never renumber released IDs.
enum ParamClapId : clap_id {
    kParamMainSwitch = 0,
    kParamAccentSwitch = 1,
    kParamBreakSwitch = 2,
    kParamAccentNote = 3,
    kParamTempo = 4,
    kParamTempoSync = 5,
    kParamTransportSync = 6,
    kParamMidiTriggers = 7,
    kParamMidiPassthrough = 8,
    kParamOutputChannel = 9,
    kParamTriggerStart = 10,
    kParamTriggerFill = 11,
    kParamTriggerNextPart = 12,
    kParamTriggerEnding = 13,
    kParamTriggerStopNow = 14,
    kParamBusyness = 15,
    kParamIntensity = 16,
    kParamTightness = 17,
    kClapParamCount = 18
};

} // namespace batteur::clap
