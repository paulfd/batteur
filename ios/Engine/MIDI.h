#pragma once
#include "Engine.h"
#include <CoreMIDI/CoreMIDI.h>

#ifdef __cplusplus
extern "C" {
#endif
// Core MIDI delivers UMP packets on a high-priority thread. Copy note and controller messages
// before forwarding to the main queue, the sole producer of player commands.
typedef void (^BTReceive)(uint8_t status, uint8_t key, uint8_t value);
OSStatus btInput(MIDIClientRef client, MIDIPortRef *port, BTReceive receive);
void btSilence(MIDIPortRef port, MIDIEndpointRef endpoint);
OSStatus btSend(MIDIPortRef port, MIDIEndpointRef endpoint, BTNote note);
#ifdef __cplusplus
}
#endif
