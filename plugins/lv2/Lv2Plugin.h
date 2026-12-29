#pragma once

#include "Core.h"
#include "InlineDisplay.h"
#include "Lv2Uris.h"
#include "ModHmi.h"
#include "Ports.h"
#include <ardour/lv2_extensions.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <lv2/atom/atom.h>
#include <lv2/atom/forge.h>
#include <lv2/core/lv2.h>
#include <lv2/log/log.h>
#include <lv2/log/logger.h>
#include <lv2/options/options.h>
#include <lv2/state/state.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>
#include <memory>
#include <mod-hmi.h>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace batteur::lv2 {

class Lv2Plugin final : public plugin::Host {
public:
    struct Features {
        LV2_URID_Map* map = nullptr;
        LV2_Worker_Schedule* worker = nullptr;
        LV2_Log_Log* log = nullptr;
        LV2_Midnam* midnam = nullptr;
        LV2_Inline_Display* inlineDisplay = nullptr;
        MOD_HMI_WidgetControl* hmi = nullptr;
        const LV2_Options_Option* options = nullptr;
    };

    Lv2Plugin(double sampleRate, const Features& features);
    ~Lv2Plugin();

    void connectPort(uint32_t port, void* data);
    void activate();
    void deactivate();
    void run(uint32_t sampleCount);

    LV2_Worker_Status work(uint32_t size, const void* data);
    LV2_Worker_Status workResponse(uint32_t size, const void* data);

    uint32_t getOptions(LV2_Options_Option* options);
    uint32_t setOptions(const LV2_Options_Option* options);

    LV2_State_Status save(LV2_State_Store_Function store, LV2_State_Handle handle, const LV2_Feature* const* features) const;
    LV2_State_Status restore(LV2_State_Retrieve_Function retrieve, LV2_State_Handle handle, const LV2_Feature* const* features);

    const std::string& midnamModel() const { return midnamModel_; }
    std::string midnam() const;

    LV2_Inline_Display_Image_Surface* renderDisplay(uint32_t maxWidth, uint32_t maxHeight);

    void hmiAddressed(uint32_t port, MOD_HMI_Addressing addressing, const MOD_HMI_AddressingInfo* info);
    void hmiUnaddressed(uint32_t port);

private:
    static constexpr uint8_t kHmiWorkTag = 0x10;
    static constexpr uint8_t kLoadPathWorkTag = 0x11;
    static constexpr uint8_t kLoadBundledWorkTag = 0x12;
    static constexpr uint8_t kLoadPathUiWorkTag = 0x13;
    static constexpr uint8_t kCancelBeatWorkTag = 0x14;
    static constexpr uint8_t kRefreshBeatInfoWorkTag = 0x15;
    static constexpr uint8_t kRetireBlobWorkTag = 0x16;
    static constexpr size_t kMaxPendingMidi = 512;
    static constexpr size_t kRetiredBlobCapacity = 16;

    struct PendingMidi {
        int64_t frame = 0;
        uint32_t size = 0;
        // Non-null for passthrough events referencing the input AtomSequence
        // buffer (valid for the duration of `run()`); handles arbitrary SysEx.
        const uint8_t* extBytes = nullptr;
        uint8_t inlineBytes[3] {};
    };

    struct BeatInfoBlob {
        uint32_t serial = 0;
        std::string data;
    };

    // plugin::Host
    bool scheduleWork(const void* data, uint32_t size) override;
    void log(plugin::LogLevel level, const char* text) override;
    void emitNote(int delay, uint8_t channel, uint8_t note, float velocity) override;

    void applyOptions(const LV2_Options_Option* options, bool notifyCore);
    void readControlPorts();
    void writeOutputPorts();
    void handleInputEvent(const LV2_Atom_Event* ev, int64_t frame);
    void handlePatchSet(const LV2_Atom_Object* obj);
    void handlePatchGet(const LV2_Atom_Object* obj);
    void handleTimePosition(const LV2_Atom_Object* obj);
    bool readNumber(const LV2_Atom* atom, double& value) const;

    void sendPatchSet(LV2_URID property, LV2_URID valueType, std::string_view value);
    void sendPatchBeatPath();
    void sendPatchBeatName();
    void sendPatchPartName();
    void sendStateChanged();
    void sendUiUpdates(uint32_t sampleCount);
    void publishBeatInfoSnapshot();
    void flushRetiredBlobs();
    void flushPendingMidi();
    void pushGeneratedMidi(int64_t frame, const uint8_t bytes[3]);
    void pushPassthroughMidi(int64_t frame, const uint8_t* bytes, uint32_t size);

    void updateDisplays(uint32_t sampleCount);
    HmiSnapshot buildHmiSnapshot() const;

    std::pair<plugin::BeatOrigin, std::string> savedBeat() const;
    void setSavedBeat(plugin::BeatOrigin origin, std::string idOrPath);

    const Features features_;
    const Uris uris_;
    const std::string midnamModel_;
    LV2_Log_Logger logger_ {};
    LV2_Atom_Forge forge_ {};
    LV2_Atom_Forge_Frame notifyFrame_ {};

    std::unique_ptr<plugin::Core> core_;

    // Connected port pointers
    std::array<void*, PORT_COUNT> ports_ {};

    // Current audio cycle state (audio thread only)
    double sampleRate_ = 48000.0;
    int blockOffset_ = 0;
    std::vector<PendingMidi> pendingMidi_;
    std::array<float, PORT_COUNT> lastPortVal_ {};
    std::array<bool, PORT_COUNT> portSeen_ {};
    bool sendBeatNotify_ = false;
    bool sendPartNotify_ = false;

    // UI telemetry (audio thread)
    bool uiActive_ = false;
    bool pendingUiTempoSync_ = false;
    uint32_t framesSinceUiState_ = 0;
    int lastUiStatus_ = -1;
    int lastUiPart_ = -1;
    int lastUiFill_ = -1;
    float lastUiTempo_ = -1.0f;
    bool lastUiCustomTempo_ = false;
    bool lastUiHeld_ = false;
    bool sendBeatInfo_ = false;
    size_t beatInfoOffset_ = 0;
    BeatInfoBlob* activeBlob_ = nullptr;
    std::atomic<BeatInfoBlob*> readyBlob_ { nullptr };
    std::atomic<uint32_t> nextBlobSerial_ { 0 };
    plugin::RetireQueue<BeatInfoBlob, kRetiredBlobCapacity> retiredBlobs_;

    // Cross-thread state for save/restore
    mutable std::mutex savedBeatMutex_;
    plugin::BeatOrigin savedOrigin_ = plugin::BeatOrigin::None;
    std::string savedBeat_;
    std::atomic<bool> sessionToLoad_ { false };

    // Inline display / MOD HMI throttling (audio thread)
    uint32_t lastDisplaySerial_ = 0;
    int lastDisplayStatus_ = -1;
    int lastDisplayPart_ = -1;
    uint32_t framesSinceDisplay_ = 0;
    uint32_t framesSinceHmi_ = 0;
    uint32_t lastHmiSerial_ = 0;
    int lastHmiStatus_ = -1;
    int lastHmiPart_ = -1;
    int lastHmiHoldTier_ = -1;

    // Owned by host UI/display thread
    std::mutex displayMutex_;
    InlineDisplayRenderer displayRenderer_;

    // MOD HMI helper (non-RT)
    std::unique_ptr<ModHmi> hmi_;
};

} // namespace batteur::lv2
