#pragma once
#include <cstdint>
#include <optional>

namespace batteur {

/**
 * @brief How the notes of a rhythm part are laid out, depending on the voice
 * that the style selects for it.
 */
enum class YamahaKit {
    Drums, // XG drum map, common to all drum kits
    Latin, // Cuban, Brazilian and Pop Latin percussion kits
    Unsupported // Melodic voices, sound effects, and kits with another layout
};

/**
 * @brief The kit selected by a program change
 *
 * @param channel the zero-based MIDI channel
 * @param bankMsb the last bank select MSB (CC 0) on that channel, if any
 * @param program the zero-based program
 */
YamahaKit yamahaKit(uint8_t channel, std::optional<uint8_t> bankMsb, uint8_t program);

/**
 * @brief The closest General MIDI percussion note for a note of a kit. XG drum
 * sounds without a counterpart (scratches, clicks, brush swirls...) are kept as
 * they are; notes that would play an unrelated sound yield nothing.
 */
std::optional<uint8_t> toGmPercussion(YamahaKit kit, uint8_t note);

}
