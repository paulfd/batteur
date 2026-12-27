#pragma once

#include "Core.h"
#include "Ids.h"
#include "Worker.h"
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

class ClapPlugin final : public ClapPluginBase, public plugin::Host {
public:
    ClapPlugin(const clap_plugin_descriptor* desc, const clap_host* host);
    ~ClapPlugin() override;

    // Lifecycle
    bool init() noexcept override;
    bool activate(double sampleRate, uint32_t minFrameCount, uint32_t maxFrameCount) noexcept override;
    void deactivate() noexcept override;
    bool startProcessing() noexcept override;
    void stopProcessing() noexcept override;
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

    // Render mode
    bool implementsRender() const noexcept override { return true; }
    bool renderSetMode(clap_plugin_render_mode mode) noexcept override;

    /// Wait for any pending background worker task (used by tests).
    void waitForWorker() const { worker_->wait(); }

private:
    enum class OutputKind : uint8_t {
        NoteOn,
        NoteOff,
        Midi
    };

    struct OutputEvent {
        uint32_t time = 0;
        OutputKind kind = OutputKind::NoteOn;
        uint8_t channel = 0;
        uint8_t key = 0;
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

    void applyClapParam(clap_id id, double value, int delay);
    void handleEvent(const clap_event_header* event);
    void flushOutputEvents(const clap_output_events* out);
    void rebuildNoteNames();
    void enqueuePresetNotification(PresetNotification note);
    void finishBeatSelection(plugin::BeatOrigin origin, const std::string& idOrPath);

    std::array<std::atomic<double>, kClapParamCount> paramValues_ {};
    std::array<bool, 5> triggerPrev_ {}; // TriggerStart .. TriggerStopNow (audio thread)

    std::atomic<bool> processing_ { false };
    std::atomic<bool> offline_ { false };

    mutable std::mutex beatMetaMutex_;
    plugin::BeatOrigin savedOrigin_ = plugin::BeatOrigin::Bundled;
    std::string savedBeat_ = plugin::kDefaultBeatId;

    std::vector<NoteNameEntry> noteNames_; // main thread
    std::vector<OutputEvent> outputEvents_; // audio thread (pre-reserved)

    std::atomic<bool> noteNameDirty_ { false };
    std::atomic<bool> stateDirty_ { false };
    std::mutex presetNotifyMutex_;
    std::vector<PresetNotification> presetNotifications_;

    std::unique_ptr<plugin::Core> core_;
    std::unique_ptr<Worker> worker_;
};

} // namespace batteur::clap
