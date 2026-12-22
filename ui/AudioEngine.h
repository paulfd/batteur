#pragma once

#include "BeatDescription.h"
#include "Player.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <miniaudio.h>
#include <sfizz.hpp> // sfz::Sfizz

namespace batteur_ui {

// Owns the batteur player, the sfizz synth and the audio output device.
//
// The player is ticked from the miniaudio callback (the real-time audio
// thread) and its note callback forwards the MIDI events to sfizz. State
// changes (start, fill, next, stop, ...) go through the player's lock-free
// message queue, so they are safe to trigger from the UI thread. Loading a
// beat or an SFZ file happens on the UI thread under a mutex that the audio
// callback also holds, so the synth is never accessed concurrently.
class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Opens the default audio output device and starts it. Returns false (and
    // sets lastError()) when no audio device is available; the UI still runs.
    bool init(double sampleRate);
    void shutdown();

    bool audioDeviceRunning() const noexcept { return deviceRunning; }

    // UI-thread entry points
    bool loadSfzFile(const std::string& path);
    bool loadBeat(std::unique_ptr<batteur::BeatDescription> description);
    void noteOn(uint8_t number, float velocity);
    void noteOff(uint8_t number);
    void allOff();
    int activeVoices();

    batteur::Player& player() noexcept { return playerInstance; }
    const batteur::BeatDescription* beat() const noexcept { return beatDescription.get(); }
    const std::string& sfzFile() const noexcept { return sfzPath; }
    const std::string& lastError() const noexcept { return errorMessage; }

private:
    static void maDataCallback(ma_device* device, void* output, const void* input, ma_uint32 frameCount);
    void renderAudio(float* output, ma_uint32 frameCount);

    std::mutex synthMutex; // guards the synth against concurrent loads from the UI thread
    ma_device device {};
    std::atomic<bool> deviceRunning { false };
    sfz::Sfizz synth;
    batteur::Player playerInstance;
    std::unique_ptr<batteur::BeatDescription> beatDescription;
    std::string sfzPath;
    std::string errorMessage;
    std::vector<float> renderBuffer;
};

}
