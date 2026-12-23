#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "AudioEngine.h"

#include <algorithm>

namespace batteur_ui {

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine()
{
    shutdown();
}

bool AudioEngine::init(double sampleRate)
{
    playerInstance.setSampleRate(sampleRate);

    {
        const std::lock_guard<std::mutex> lock { synthMutex };
        synth.setSampleRate(static_cast<float>(sampleRate));
        synth.setSamplesPerBlock(512);
        synth.setNumVoices(64);
    }

    // The note callback runs on the audio thread from inside Player::tick(),
    // which is only called with synthMutex held, so touching the synth here is
    // safe.
    playerInstance.setNoteCallback([this](int delay, uint8_t number, float velocity) {
        if (velocity > 0.0f)
            synth.hdNoteOn(delay, number, velocity);
        else
            synth.hdNoteOff(delay, number, 0.0f);
    });

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate = static_cast<ma_uint32>(sampleRate);
    config.dataCallback = &AudioEngine::maDataCallback;
    config.pUserData = this;

    if (ma_device_init(nullptr, &config, &device) != MA_SUCCESS) {
        errorMessage = "failed to open the default audio output device";
        return false;
    }

    if (ma_device_start(&device) != MA_SUCCESS) {
        errorMessage = "failed to start the audio output device";
        ma_device_uninit(&device);
        return false;
    }

    deviceRunning = true;
    return true;
}

void AudioEngine::shutdown()
{
    if (deviceRunning) {
        ma_device_stop(&device);
        ma_device_uninit(&device);
        deviceRunning = false;
    }
}

bool AudioEngine::loadSfzFile(const std::string& path)
{
    const std::lock_guard<std::mutex> lock { synthMutex };
    if (!synth.loadSfzFile(path)) {
        errorMessage = "sfizz could not load the file";
        return false;
    }

    synth.allSoundOff();
    sfzPath = path;
    errorMessage.clear();
    return true;
}

bool AudioEngine::loadBeat(std::unique_ptr<batteur::BeatDescription> description)
{
    if (!description || description->parts.empty()) {
        errorMessage = "the beat description has no parts";
        return false;
    }

    {
        const std::lock_guard<std::mutex> lock { synthMutex };
        synth.allSoundOff();
    }

    // Player::loadBeatDescription locks the callback guard, making it mutually
    // exclusive with tick() on the audio thread, so the old description can be
    // released right after this call.
    if (!playerInstance.loadBeatDescription(*description)) {
        errorMessage = "the player rejected the beat description";
        return false;
    }

    beatDescription = std::move(description);
    errorMessage.clear();
    return true;
}

void AudioEngine::noteOn(uint8_t number, float velocity)
{
    const std::lock_guard<std::mutex> lock { synthMutex };
    synth.hdNoteOn(0, number, velocity);
}

void AudioEngine::noteOff(uint8_t number)
{
    const std::lock_guard<std::mutex> lock { synthMutex };
    synth.hdNoteOff(0, number, 0.0f);
}

void AudioEngine::allOff()
{
    const std::lock_guard<std::mutex> lock { synthMutex };
    playerInstance.allOff();
    synth.allSoundOff();
}

int AudioEngine::activeVoices()
{
    const std::lock_guard<std::mutex> lock { synthMutex };
    return synth.getNumActiveVoices();
}

void AudioEngine::maDataCallback(ma_device* device, void* output, const void* /*input*/, ma_uint32 frameCount)
{
    auto* self = static_cast<AudioEngine*>(device->pUserData);
    auto* out = static_cast<float*>(output);
    std::fill(out, out + 2 * frameCount, 0.0f);

    if (self->deviceRunning)
        self->renderAudio(out, frameCount);
}

void AudioEngine::renderAudio(float* output, ma_uint32 frameCount)
{
    const std::lock_guard<std::mutex> lock { synthMutex };

    playerInstance.tick(static_cast<int>(frameCount));

    if (renderBuffer.size() < 2u * frameCount)
        renderBuffer.resize(2u * frameCount);

    float* channels[2] = { renderBuffer.data(), renderBuffer.data() + frameCount };
    synth.renderBlock(channels, frameCount, 1);

    for (ma_uint32 i = 0; i < frameCount; ++i) {
        output[2 * i] = channels[0][i];
        output[2 * i + 1] = channels[1][i];
    }
}

}
