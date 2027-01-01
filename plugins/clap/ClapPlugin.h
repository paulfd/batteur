#pragma once

#include "Core.h"
#include "EditorHost.h"
#include "Ids.h"
#include "UiQueue.h"
#include <array>
#include <atomic>
#include <clap/helpers/plugin.hh>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace batteur::clap {

using ClapPluginBase = ::clap::helpers::Plugin<
    ::clap::helpers::MisbehaviourHandler::Ignore,
    ::clap::helpers::CheckingLevel::Minimal>;

class ClapPlugin : public ClapPluginBase, public plugin::Host, public plugin::EditorHost {
public:
    ClapPlugin(const clap_plugin_descriptor* desc, const clap_host* host);
    ~ClapPlugin() override;

    // Lifecycle
    bool init() noexcept override;
    bool activate(double sampleRate, uint32_t minFrameCount, uint32_t maxFrameCount) noexcept override;
    void deactivate() noexcept override;
    void reset() noexcept override;
    clap_process_status process(const clap_process* process) noexcept override;
    void onMainThread() noexcept override;

    // Note ports (no audio ports: pure note generator / effect)
    bool implementsNotePorts() const noexcept override { return true; }
    uint32_t notePortsCount(bool isInput) const noexcept override;
    bool notePortsInfo(uint32_t index, bool isInput, clap_note_port_info* info) const noexcept override;

    // Note names
    bool implementsNoteName() const noexcept override { return true; }
    uint32_t noteNameCount() noexcept override;
    bool noteNameGet(uint32_t index, clap_note_name* noteName) noexcept override;

    // Parameters
    bool implementsParams() const noexcept override { return true; }
    uint32_t paramsCount() const noexcept override;
    bool paramsInfo(uint32_t index, clap_param_info* info) const noexcept override;
    bool paramsValue(clap_id id, double* value) noexcept override;
    bool paramsValueToText(clap_id id, double value, char* text, uint32_t size) noexcept override;
    bool paramsTextToValue(clap_id id, const char* text, double* value) noexcept override;
    int32_t getParamIndexForParamId(clap_id id) const noexcept override;
    bool isValidParamId(clap_id id) const noexcept override;
    void paramsFlush(const clap_input_events* in, const clap_output_events* out) noexcept override;

    // Remote controls
    bool implementRemoteControls() const noexcept override { return true; }
    uint32_t remoteControlsPageCount() noexcept override;
    bool remoteControlsPageGet(uint32_t index, clap_remote_controls_page* page) noexcept override;

    // State
    bool implementsState() const noexcept override { return true; }
    bool stateSave(const clap_ostream* stream) noexcept override;
    bool stateLoad(const clap_istream* stream) noexcept override;

    // Preset load
    bool implementsPresetLoad() const noexcept override { return true; }
    bool presetLoadFromLocation(uint32_t locationKind, const char* location, const char* loadKey) noexcept override;

    // plugin::EditorHost
    const char* formatName() const override { return "CLAP plugin"; }
    const std::vector<plugin::BundledBeat>& bundledBeats() const override;
    std::shared_ptr<const plugin::BeatInfo> beatInfo() const override;
    plugin::BeatStatus beatStatus() const override;
    plugin::PlaybackState playbackState() const override;
    size_t drainHits(plugin::HitEvent* out, size_t maxCount) override;
    bool hasParam(plugin::ParamId) const override { return true; }
    float paramValue(plugin::ParamId id) const override;
    void beginEdit(plugin::ParamId id) override;
    void setParam(plugin::ParamId id, float value) override;
    void endEdit(plugin::ParamId id) override;
    void resetTempoToBeat() override;
    void triggerAction(plugin::Action action) override;
    void loadBundledBeat(std::string_view id) override;
    void loadBeatFile(std::string_view path) override;
    void cancelPendingBeat() override;

    // --- Audio-thread / inactive helpers for standalone host ---
    void disableHostSync() noexcept;
    void triggerActionRt(plugin::Action action) noexcept { core_->triggerAction(action); }
    void setTempoRt(float bpm) noexcept { applyClapParam(kParamTempo, static_cast<double>(bpm)); }
    void setFeelRt(clap_id param, float position) noexcept { applyClapParam(param, static_cast<double>(position)); }
    TimeSignature activeBeatSignatureRt() const noexcept
    {
        const auto* info = core_->activeBeatInfo();
        return info ? TimeSignature { info->timeNum, info->timeDenom } : TimeSignature { 4, 4 };
    }

private:
    enum class OutputKind : uint8_t {
        NoteOn,
        NoteOff,
        Midi
    };

    struct OutputEvent {
        uint32_t time = 0;
        OutputKind kind = OutputKind::NoteOn;
        int16_t channel = 0;
        int16_t key = 0;
        double velocity = 0.0;
        int32_t noteId = -1;
        uint8_t midi[3] {};
    };

    struct NoteNameEntry {
        uint8_t key = 0;
        std::string name;
    };

    struct PresetNotification {
        uint32_t locationKind = 0;
        std::string location;
        std::string loadKey;
        bool ok = false;
        std::string error;
    };

    // plugin::Host
    bool scheduleWork(const void* data, uint32_t size) override;
    void log(plugin::LogLevel level, const char* text) override;
    void emitNote(int delay, uint8_t channel, uint8_t note, float velocity) override;

    void applyClapParam(clap_id id, double value);
    void applyRestoredParams() noexcept;
    void syncAdoptedTempo(const clap_output_events* out) noexcept;
    void handleEvent(const clap_event_header* event);
    void handleUiEvents(const clap_output_events* out);
    void requestUiFlush();
    void tellHost(const UiEvent& event, const clap_output_events* out) const;
    void flushOutputEvents(const clap_output_events* out);
    void rebuildNoteNames();
    void enqueuePresetNotification(PresetNotification note);
    void finishBeatSelection(plugin::BeatOrigin origin, const std::string& idOrPath);
    bool loadBeatFromUi(plugin::BeatOrigin origin, std::string_view idOrPath);

    std::array<std::atomic<double>, kClapParamCount> paramValues_ {};
    std::array<bool, 5> triggerPrev_ {}; // TriggerStart .. TriggerStopNow (audio thread)
    std::atomic<bool> paramsRestored_ { false };
    uint32_t blockOffset_ = 0; // audio thread

    UiQueue uiQueue_;

    mutable std::mutex beatMetaMutex_;
    plugin::BeatOrigin savedOrigin_ = plugin::BeatOrigin::Bundled;
    std::string savedBeat_ = plugin::kDefaultBeatId;

    std::vector<NoteNameEntry> noteNames_; // main thread
    std::vector<OutputEvent> outputEvents_; // audio thread (pre-reserved)

    std::atomic<bool> retireDirty_ { false };
    std::atomic<bool> noteNameDirty_ { false };
    std::atomic<bool> stateDirty_ { false };
    std::atomic<bool> tempoRescanDirty_ { false };
    std::mutex presetNotifyMutex_;
    std::vector<PresetNotification> presetNotifications_;

    std::unique_ptr<plugin::Core> core_;
};

/// Provided by batteur_clap (with Visage GUI when BATTEUR_CLAP_UI=ON, else headless ClapPlugin).
ClapPlugin* createPluginInstance(const clap_plugin_descriptor* desc, const clap_host* host);

} // namespace batteur::clap
