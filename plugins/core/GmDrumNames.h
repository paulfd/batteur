#pragma once

#include "Types.h"
#include <cstdint>
#include <string>

namespace batteur::plugin {

/// Human-readable drum name for General MIDI percussion notes (35..81) plus
/// commonly used AVL Drumkits extended articulations (26..34).
inline const char* gmDrumName(uint8_t note) noexcept
{
    switch (note) {
    case 26: return "Hi-Hat Open Edge";
    case 27: return "High Q";
    case 28: return "Slap";
    case 29: return "Scratch Push";
    case 30: return "Scratch Pull";
    case 31: return "Sticks";
    case 32: return "Square Click";
    case 33: return "Metronome Click";
    case 34: return "Metronome Bell";
    case 35: return "Acoustic Bass Drum";
    case 36: return "Kick";
    case 37: return "Side Stick";
    case 38: return "Snare";
    case 39: return "Hand Clap";
    case 40: return "Electric Snare";
    case 41: return "Low Floor Tom";
    case 42: return "Closed Hi-Hat";
    case 43: return "High Floor Tom";
    case 44: return "Pedal Hi-Hat";
    case 45: return "Low Tom";
    case 46: return "Open Hi-Hat";
    case 47: return "Low-Mid Tom";
    case 48: return "Hi-Mid Tom";
    case 49: return "Crash Cymbal 1";
    case 50: return "High Tom";
    case 51: return "Ride Cymbal 1";
    case 52: return "Chinese Cymbal";
    case 53: return "Ride Bell";
    case 54: return "Tambourine";
    case 55: return "Splash Cymbal";
    case 56: return "Cowbell";
    case 57: return "Crash Cymbal 2";
    case 58: return "Vibraslap";
    case 59: return "Ride Cymbal 2";
    case 60: return "Hi Bongo";
    case 61: return "Low Bongo";
    case 62: return "Mute Hi Conga";
    case 63: return "Open Hi Conga";
    case 64: return "Low Conga";
    case 65: return "High Timbale";
    case 66: return "Low Timbale";
    case 67: return "High Agogo";
    case 68: return "Low Agogo";
    case 69: return "Cabasa";
    case 70: return "Maracas";
    case 71: return "Short Whistle";
    case 72: return "Long Whistle";
    case 73: return "Short Guiro";
    case 74: return "Long Guiro";
    case 75: return "Claves";
    case 76: return "Hi Wood Block";
    case 77: return "Low Wood Block";
    case 78: return "Mute Cuica";
    case 79: return "Open Cuica";
    case 80: return "Mute Triangle";
    case 81: return "Open Triangle";
    default: return nullptr;
    }
}

/// Calls `fn(note, name)` for every trigger keyswitch (12..20) and every drum
/// note used by `beat` (if non-null), with General MIDI names where known.
template <typename Func>
void forEachNoteName(const BeatInfo* beat, Func&& fn)
{
    for (uint8_t note = kFirstTriggerNote; note <= kLastTriggerNote; ++note) {
        if (const char* name = midiTriggerName(note))
            fn(note, std::string("Trigger: ") + name);
    }

    if (!beat)
        return;

    for (uint8_t note = 0; note < 128; ++note) {
        if (!beat->usedNotes[note])
            continue;

        if (const char* gm = gmDrumName(note))
            fn(note, std::string(gm));
        else
            fn(note, "Drum " + std::to_string(note));
    }
}

} // namespace batteur::plugin
