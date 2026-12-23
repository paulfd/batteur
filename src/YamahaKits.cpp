#include "YamahaKits.h"

namespace {

constexpr uint8_t drumChannel { 9 };
constexpr uint8_t normalBank { 0 };
constexpr uint8_t gm2DrumBank { 120 };
constexpr uint8_t sfxBank { 126 };
constexpr uint8_t drumBank { 127 };

// Cuban Kit, Cuban Kit 2, Brazilian Kit, Pop Latin Kit and Pop Latin Kit 2
constexpr uint8_t firstLatinKit { 40 };
constexpr uint8_t lastLatinKit { 44 };

// The XG drum map adds sounds below and above the GM percussion range (35..81).
// Fold the ones with a GM counterpart into that range so that GM drum kits play
// them.
uint8_t fromXgDrums(uint8_t note)
{
    switch (note) {
    case 13: // Surdo Mute
        return 41; // Low Floor Tom
    case 14: // Surdo Open
        return 43; // High Floor Tom
    case 19: // Finger Snap
        return 39; // Hand Clap
    case 25: // Brush Tap
    case 27: // Brush Slap
    case 28: // Brush Tap Swirl
    case 29: // Snare Roll
    case 31: // Snare Soft / L
    case 34: // Open Rim Shot
        return 38; // Acoustic Snare
    case 30: // Castanet
    case 32: // Sticks
        return 75; // Claves
    case 33: // Kick Soft / Bass Drum L
        return 35; // Acoustic Bass Drum
    case 82: // Shaker
        return 70; // Maracas
    default:
        return note;
    }
}

// These kits have their own layout, that shares nothing with the GM one. They
// hold more articulations than GM: the touches and slaps of a conga go to the
// muted conga, open strokes to the open ones.
std::optional<uint8_t> fromLatinKit(uint8_t note)
{
    switch (note) {
    case 13: // Cajon Low
        return 64; // Low Conga
    case 14: // Cajon Slap
    case 15: // Cajon Tip
        return 62; // Mute Hi Conga
    case 16: // Claves High
    case 17: // Claves Low
    case 21: // Castanet
        return 75; // Claves
    case 18: // Hand Clap
    case 20: // Finger Snap
        return 39; // Hand Clap
    case 22: // Conga H Tip
    case 23: // Conga H Heel
    case 25: // Conga H Mute
    case 27: // Conga H Slap
    case 28: // Conga H Slap Mute
    case 29: // Conga L Tip
    case 30: // Conga L Heel
    case 32: // Conga L Mute
    case 34: // Conga L Slap
        return 62; // Mute Hi Conga
    case 24: // Conga H Open
    case 26: // Conga H Slap Open
        return 63; // Open Hi Conga
    case 31: // Conga L Open
    case 33: // Conga L Slap Open
    case 35: // Conga L Slide
        return 64; // Low Conga
    case 36: // Bongo H Open, 1 finger
    case 37: // Bongo H Open, 3 fingers
    case 38: // Bongo H Rim
    case 39: // Bongo H Tip
    case 40: // Bongo H Heel
    case 41: // Bongo H Slap
    case 69: // Tamborim Open
    case 70: // Tamborim Mute
    case 71: // Tamborim Tip
        return 60; // Hi Bongo
    case 42: // Bongo L Open, 1 finger
    case 43: // Bongo L Open, 3 fingers
    case 44: // Bongo L Rim
    case 45: // Bongo L Tip
    case 46: // Bongo L Heel
    case 47: // Bongo L Slap
        return 61; // Low Bongo
    case 48: // Timbale L Open
        return 66; // Low Timbale
    case 54: // Timbale H Open
        return 65; // High Timbale
    case 53: // Paila L, the shell of the timbales
    case 59: // Paila H
        return 37; // Side Stick
    case 60: // Cowbell Top
    case 61: // Cowbell 1
    case 62: // Cowbell 2
    case 63: // Cowbell 3
    case 77: // Cowbell High 1
    case 78: // Cowbell High 2
        return 56; // Cowbell
    case 64: // Guiro Short
    case 66: // Metal Guiro Short
        return 73; // Short Guiro
    case 65: // Guiro Long
    case 67: // Metal Guiro Long
        return 74; // Long Guiro
    case 68: // Tambourine
        return 54; // Tambourine
    case 72: // Maracas
    case 73: // Shaker
        return 70; // Maracas
    case 74: // Cabasa
    case 79: // Shekere
    case 80: // Shekere Tone
        return 69; // Cabasa
    case 75: // Cuica Mute
        return 78; // Mute Cuica
    case 76: // Cuica Open
        return 79; // Open Cuica
    case 81: // Triangle Mute
        return 80; // Mute Triangle
    case 82: // Triangle Open
        return 81; // Open Triangle
    case 84: // Wind Chime
        return 84; // Belltree in the XG drum map, outside of GM
    default:
        return {};
    }
}

} // anonymous namespace

namespace batteur {

YamahaKit yamahaKit(uint8_t channel, std::optional<uint8_t> bankMsb, uint8_t program)
{
    // Without a bank nothing says that the part isn't what it is routed to
    if (!bankMsb)
        return YamahaKit::Drums;

    switch (*bankMsb) {
    case drumBank:
    case gm2DrumBank:
        return YamahaKit::Drums;
    case sfxBank:
        return program >= firstLatinKit && program <= lastLatinKit ? YamahaKit::Latin : YamahaKit::Unsupported;
    case normalBank:
        // GM files reset the bank of the drum channel, which still plays drums
        return channel == drumChannel ? YamahaKit::Drums : YamahaKit::Unsupported;
    default:
        return YamahaKit::Unsupported;
    }
}

std::optional<uint8_t> toGmPercussion(YamahaKit kit, uint8_t note)
{
    switch (kit) {
    case YamahaKit::Drums:
        return fromXgDrums(note);
    case YamahaKit::Latin:
        return fromLatinKit(note);
    case YamahaKit::Unsupported:
        break;
    }

    return {};
}

}
