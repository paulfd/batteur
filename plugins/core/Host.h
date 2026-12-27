#pragma once

#include "Types.h"
#include <cstdint>

namespace batteur::plugin {

/// Callbacks implemented by each plugin format (LV2, CLAP) for Core.
class Host {
public:
    virtual ~Host() = default;

    /// Schedule work on a background thread. Must be safe to call from the audio thread.
    virtual bool scheduleWork(const void* data, uint32_t size) = 0;

    /// Emit a diagnostic log message.
    virtual void log(LogLevel level, const char* text) = 0;

    /// Emit a generated drum note from the audio thread (velocity == 0 means note-off).
    virtual void emitNote(int delay, uint8_t channel, uint8_t note, float velocity) = 0;
};

} // namespace batteur::plugin
