#pragma once
#include "BeatDescription.h"

namespace batteur {

/**
 * @brief Prepare what the busyness, the intensity and the tightness of the player do
 * to each note: which hits leave or come, which ones are the accents, and how far they
 * can move.
 *
 * This fills Part::variedLoop and the fields of all the notes once and for all when the
 * beat loads, so that the audio thread has little left to compute.
 */
void prepareVariations(BeatDescription& beat);

}
