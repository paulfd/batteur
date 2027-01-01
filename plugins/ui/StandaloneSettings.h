#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace batteur::ui {

/**
 * @brief Interface for controls that only exist in the standalone application:
 *        master volume, SFZ drum kits, audio devices, and MIDI pedal learn.
 *
 * All methods run on the UI thread.
 */
class StandaloneSettings {
public:
    virtual ~StandaloneSettings() = default;

    // --- Audio devices (modeled on sfizz-ui DeviceSettings) ---
    enum class AudioSetting {
        System,
        Output,
        BufferSize,
    };

    struct Choice {
        std::string id;
        std::string name;
        bool current = false;
    };

    virtual std::vector<Choice> audioChoices(AudioSetting setting) = 0;
    virtual std::string currentAudioName(AudioSetting setting) = 0;
    virtual void chooseAudio(AudioSetting setting, const std::string& id) = 0;

    virtual bool audioRunning() const = 0;
    virtual std::string audioStatus() const = 0;
    virtual std::string audioDetails() const = 0;
    virtual void retryAudio() = 0;
    virtual void stopAllSound() = 0;

    // --- Sound / Kits ---
    struct KitInfo {
        std::string id;
        std::string name;
    };

    virtual float volume() const = 0;
    virtual void setVolume(float gain) = 0;

    virtual const std::vector<KitInfo>& kits() const = 0;
    virtual std::string currentKitId() const = 0;
    virtual std::string sfzPath() const = 0;
    virtual void selectKit(const std::string& id) = 0;
    virtual void loadSfzFile(const std::string& path) = 0;
    virtual bool kitLoading() const = 0;
    virtual std::string kitError() const = 0;

    // --- MIDI pedal & mappings (mirroring web/site/midi.js) ---
    enum class MidiControl {
        Main = 0,
        Accent,
        Break,
        Tap,
        Busyness,
        Intensity,
        Tightness,
        kCount
    };

    virtual std::vector<Choice> midiDeviceChoices() = 0;
    virtual std::string currentMidiDeviceName() = 0;
    virtual void chooseMidiDevice(const std::string& id) = 0;
    virtual bool midiConnected() const = 0;
    virtual std::string midiStatus() const = 0;
    virtual size_t midiActivityCount() const = 0;
    virtual std::string lastMidiMessage() const = 0;

    virtual std::string midiMappingDescription(MidiControl control) const = 0;
    virtual bool hasMidiMapping(MidiControl control) const = 0;
    virtual bool isLearningMidi(MidiControl control) const = 0;
    virtual void beginMidiLearn(MidiControl control) = 0;
    virtual void cancelMidiLearn() = 0;
    virtual void clearMidiMapping(MidiControl control) = 0;
    /// The positions of a slider at both ends of its controller, in percent
    struct MidiRange {
        int from = -100;
        int to = 100;
    };
    virtual MidiRange midiRange(MidiControl control) const = 0;
    virtual void setMidiRange(MidiControl control, MidiRange range) = 0;
};

} // namespace batteur::ui
