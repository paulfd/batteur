#include "MIDI.h"

OSStatus btInput(MIDIClientRef client, MIDIPortRef *port, BTReceive receive) {
    return MIDIInputPortCreateWithProtocol(client, CFSTR("Batteur In"), kMIDIProtocol_1_0,
        port, ^(const MIDIEventList *list, void *) {
            static constexpr unsigned lengths[16] = {1,1,1,2,2,4,1,1,2,2,2,3,3,4,4,4};
            const MIDIEventPacket *packet = list->packet;
            for (UInt32 i = 0; i < list->numPackets; ++i, packet = MIDIEventPacketNext(packet)) {
                for (UInt32 j = 0; j < packet->wordCount;) {
                    const UInt32 word = packet->words[j];
                    j += lengths[word >> 28];
                    if ((word >> 28) != 2)
                        continue;

                    const unsigned status = (word >> 20) & 15;
                    const uint8_t key = (word >> 8) & 127;
                    const uint8_t velocity = word & 127;
                    if (status == 8 || status == 9 || status == 11)
                        receive((word >> 16) & 255, key, status == 8 ? 0 : velocity);
                }
            }
        });
}

static OSStatus sendWord(MIDIPortRef port, MIDIEndpointRef endpoint, UInt32 word) {
    MIDIEventList list;
    auto packet = MIDIEventListInit(&list, kMIDIProtocol_1_0);
    MIDIEventListAdd(&list, sizeof(list), packet, 0, 1, &word);
    return MIDISendEventList(port, endpoint, &list);
}

void btSilence(MIDIPortRef port, MIDIEndpointRef endpoint) {
    sendWord(port, endpoint, 0x20b97b00u); // All Notes Off, channel 10.
}

OSStatus btSend(MIDIPortRef port, MIDIEndpointRef endpoint, BTNote note) {
    // General MIDI drums on channel 10.
    const UInt32 word = (note.velocity ? 0x20990000u : 0x20890000u)
        | (UInt32(note.key) << 8) | note.velocity;
    return sendWord(port, endpoint, word);
}
