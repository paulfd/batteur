#pragma once
#include "BeatDescription.h"
#include <cstdint>
#include <memory>
#include <system_error>
#include <vector>

namespace batteur {

/**
 * @brief Yamaha style files (.sty, .prs and the other SFF variants) are
 * standard MIDI files followed by proprietary chunks.
 */
bool isStyleFile(const std::vector<uint8_t>& data);

/**
 * @brief Build a beat from the drum parts of a Yamaha style file.
 *
 * @param file the file the data was read from, whose stem names the beat
 * when the style does not
 * @param data the whole content of the file
 */
std::unique_ptr<BeatDescription> buildFromStyleData(const fs::path& file, const std::vector<uint8_t>& data, std::error_code& error);

}
