#pragma once

#include "../clap/ClapPlugin.h"
#include "../ui/StandaloneSettings.h"
#include "../ui/TapTempo.h"
#include "Audio.h"
#include "KitManager.h"
#include "Midi.h"
#include "MidiMapper.h"
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace batteur::standalone {

class App final : public AudioOutput::Client, public ui::StandaloneSettings {
public:
    struct Settings {
        AudioOutput::Settings audio;
        std::string midiInput = MidiInputs::kAll;
        float volume = 0.8f;
        std::string kitId = "Tiny_Black_Pearl";
        std::string sfzPath;
        nlohmann::json midiMappings = nlohmann::json::object();
    };

    App(Settings settings, std::string sessionFile);
    ~App() override;

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    void start(const std::string& initialBeatPath = {}, const std::string& initialSfzPath = {},
        double preferredSampleRate = 0.0);
    void update();
    void saveSessionNow();

    plugin::EditorHost& editorHost() noexcept { return *plugin_; }
    clap::ClapPlugin& clapPlugin() noexcept { return *plugin_; }
    KitManager& kitManager() noexcept { return kits_; }
    MidiMapper& midiMapper() noexcept { return mapper_; }

    /// Inject a raw MIDI message (for tests and hardware MIDI).
    void injectMidi(uint8_t status, uint8_t data1, uint8_t data2, MidiMessage::Clock::time_point time = MidiMessage::Clock::now());

    std::function<void(const Settings&)> onSettingsChanged;

    // --- ui::StandaloneSettings ---
    std::vector<Choice> audioChoices(AudioSetting setting) override;
    std::string currentAudioName(AudioSetting setting) override;
    void chooseAudio(AudioSetting setting, const std::string& id) override;
    bool audioRunning() const override;
    std::string audioStatus() const override;
    std::string audioDetails() const override;
    void retryAudio() override;
    void stopAllSound() override;

    float volume() const override;
    void setVolume(float gain) override;
    const std::vector<KitInfo>& kits() const override;
    std::string currentKitId() const override;
    std::string sfzPath() const override;
    void selectKit(const std::string& id) override;
    void loadSfzFile(const std::string& path) override;
    bool kitLoading() const override;
    std::string kitError() const override;

    std::vector<Choice> midiDeviceChoices() override;
    std::string currentMidiDeviceName() override;
    void chooseMidiDevice(const std::string& id) override;
    bool midiConnected() const override;
    std::string midiStatus() const override;
    size_t midiActivityCount() const override;
    std::string lastMidiMessage() const override;
    std::string midiMappingDescription(MidiControl control) const override;
    bool hasMidiMapping(MidiControl control) const override;
    bool isLearningMidi(MidiControl control) const override;
    void beginMidiLearn(MidiControl control) override;
    void cancelMidiLearn() override;
    void clearMidiMapping(MidiControl control) override;
    MidiRange midiRange(MidiControl control) const override;
    void setMidiRange(MidiControl control, MidiRange range) override;

private:
    // AudioOutput::Client
    void prepareAudio(uint32_t sampleRate) override;
    void renderAudio(float* interleavedStereo, uint32_t frames) override;
    void finishAudio() override;

    void drainMidiForAudio(uint32_t frames, std::vector<clap_event_midi>& outMidi);
    void loadSession();
    void saveSession();
    void notifySettingsChanged();
    std::string currentAudioId(AudioSetting setting) const;
    static std::string audioNameOf(AudioSetting setting, const std::string& id);

    Settings settings_;
    std::string sessionFile_;
    double sampleRate_ = 48000.0;
    bool active_ = false;
    int64_t steadyTime_ = 0;

    clap_host host_ {};
    std::unique_ptr<clap::ClapPlugin> plugin_;
    KitManager kits_;
    MidiQueue midiQueue_;
    MidiInputs midi_;
    MidiMapper mapper_;
    mutable std::mutex mapperMutex_;

    AudioOutput audio_;
    std::atomic<bool> stopWanted_ { false };
    std::atomic<bool> audioPrepared_ { false };
    std::atomic<bool> midiMappingsDirty_ { false };

    // Audio-thread buffers (pre-allocated)
    std::array<float, KitManager::kMaxBlockFrames> left_ {};
    std::array<float, KitManager::kMaxBlockFrames> right_ {};
    std::vector<clap_event_midi> midiEvents_;

    // Periodic retry / autosave timers
    using Clock = std::chrono::steady_clock;
    Clock::time_point nextAudioRetry_ {};
    Clock::time_point nextMidiUpdate_ {};
    Clock::time_point nextSessionSave_ {};
    std::string lastSavedSession_;

    // Tap tempo state for MIDI-mapped Tap
    ui::TapTempo midiTapTempo_;
};

} // namespace batteur::standalone
