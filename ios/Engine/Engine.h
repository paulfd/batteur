#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BTPlayer BTPlayer;
typedef struct {
    const char *id, *name, *family;
    int bpm, numerator, denominator;
} BTBeat;
// A hit to draw. The sizes are parts of the radius of the dial.
typedef struct {
    float phase, radius, opacity, flash; // The flash, from 0 to 1, adds to the radius
    float reachStart, reachEnd; // Phases where it can be when the beat is loose
    int ring;
    bool hollow; // About to come, or added to the beat while it is stopped
} BTDot;
typedef struct {
    bool held, canMove;
    int comingPart; // -1 when no part is highlighted
    float sweep; // fraction of the pad covered by the next color
    uint32_t tierColor, sweepColor; // Batteur theme ARGB
    const char *releaseTitle, *hint, *holdLegend; // null when hidden
} BTSwitchFeedback;
typedef struct {
    int state, part, fill, count, fills, numerator, denominator;
    float tempo, phase;
    BTSwitchFeedback feedback;
    bool hasBreak, tempoCustomized;
    const char *id, *name, *pending, *author, *license;
} BTSnapshot;
typedef struct {
    uint8_t key, velocity;
} BTNote;

BTPlayer* btCreate(void);
void btDestroy(BTPlayer*);
int btCount(void);
BTBeat btBeat(int index);
// May run on a background loader. Publish a new kit only after successful load.
bool btKit(BTPlayer*, const char* path);
// Only invokes copy during this call, for relative paths inside the selected kit.
// Pass null for copy and context to reopen an existing local import.
typedef bool (*BTCopyKitFile)(void* context, const char* relativePath);
bool btImportedKit(BTPlayer*, const char* root, const char* sfz, BTCopyKitFile copy, void* context);
bool btLoad(BTPlayer*, const char* id, bool file);
// Single producer (UI thread, including forwarded MIDI).
void btCancel(BTPlayer*);
void btTempo(BTPlayer*, float bpm);
// From -1 to 1. At 0, the beat plays as written. Any thread.
void btFeel(BTPlayer*, float busyness, float intensity, float tightness);
void btNote(BTPlayer*, uint8_t key, uint8_t velocity);
bool btOutput(BTPlayer*, BTNote* note);
// Snapshot strings, part names and dots are valid until the next poll.
BTSnapshot btPoll(BTPlayer*);
const char* btPart(BTPlayer*, int index);
bool btDot(BTPlayer*, int index, BTDot*);
// Audio thread only. Fixed 48 kHz, planar stereo.
void btRender(BTPlayer*, float* left, float* right, int frames);

#ifdef __cplusplus
}
#endif
