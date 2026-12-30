#pragma once
#include "BeatDescription.h"

namespace batteur {

/**
 * @brief Prepare what the busyness of the player changes in the main loop of each
 * part: which hits leave when it goes down, and which ones come when it goes up.
 *
 * This fills Part::variedLoop once and for all when the beat loads, so that the
 * player only has to compare each hit with the current busyness.
 */
void prepareVariations(BeatDescription& beat);

}
