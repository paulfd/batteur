#pragma once

#include "Types.h"
#include <memory>
#include <string>

namespace batteur::lv2 {

/// Generates an MMA MIDINameDocument XML listing trigger keyswitches (12..20)
/// and the active beat's drum notes with General MIDI names.
std::string midnamDocument(const std::shared_ptr<const plugin::BeatInfo>& beat, const std::string& model);

} // namespace batteur::lv2
