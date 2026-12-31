#pragma once

#include <cstdint>

namespace batteur::lv2 {

/// Port indices for the batteur LV2 plugin.
/// Indices 0..21 MUST NEVER change to preserve existing host sessions.
enum PortIndex : uint32_t {
    PORT_IN = 0,
    PORT_OUT = 1,
    PORT_MAIN = 2,
    PORT_ACCENT = 3,
    PORT_ACCENT_NOTE = 4,
    PORT_TIME_NUM = 5,
    PORT_TIME_DENOM = 6,
    PORT_BAR_POS = 7,
    PORT_STATUS = 8,
    PORT_PART_INDEX = 9,
    PORT_PART_TOTAL = 10,
    PORT_FILL_INDEX = 11,
    PORT_FILL_TOTAL = 12,
    PORT_TEMPO = 13,
    PORT_TEMPO_SYNC = 14,
    PORT_BREAK = 15,
    // Optional ports added in minor version 3
    PORT_TRANSPORT_SYNC = 16,
    PORT_MIDI_TRIGGERS = 17,
    PORT_MIDI_PASSTHROUGH = 18,
    // Optional ports added in minor version 5
    PORT_BUSYNESS = 19,
    PORT_INTENSITY = 20,
    PORT_TIGHTNESS = 21,
    PORT_COUNT = 22
};

} // namespace batteur::lv2
