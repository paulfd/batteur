#pragma once

#include "Types.h"
#include <atomic>
#include <cstdint>
#include <mod-hmi.h>
#include <mutex>
#include <string>
#include <vector>

namespace batteur::lv2 {

struct HmiSnapshot {
    plugin::Status status = plugin::Status::Stopped;
    int partIndex = 0;
    int partTotal = 0;
    std::string partName;
    int timeNum = 4;
    float barPosition = 0.0f;
    bool hasError = false;
    std::string errorMessage;
    uint32_t loadSerial = 0;
    bool mainHeld = false;
    plugin::HoldAction holdAction = plugin::HoldAction::Fill;
    int holdTier = 0;
    int holdTargetPart = -1;
    std::string holdTargetName;
};

/// Hardware feedback on MOD devices (LED color, display value, bar indicator,
/// and error popups on failed beat loads).
class ModHmi {
public:
    explicit ModHmi(MOD_HMI_WidgetControl* widget);

    /// True if at least one plugin port is addressed to a hardware control.
    bool addressed() const noexcept { return numAddressed_.load(std::memory_order_acquire) > 0; }

    // Non real-time threads only
    void address(uint32_t port, MOD_HMI_Addressing addressing, const MOD_HMI_AddressingInfo* info, const HmiSnapshot& snap);
    void unaddress(uint32_t port);
    void update(const HmiSnapshot& snap);

private:
    struct Slot {
        MOD_HMI_Addressing addressing = nullptr;
        uint32_t caps = 0;
        MOD_HMI_LED_Colour colour = MOD_HMI_LED_Colour_Off;
        int blink = 0;
        std::string value;
        float indicator = -1.0f;
    };

    void updateSlot(uint32_t port, const HmiSnapshot& snap);

    MOD_HMI_WidgetControl* const widget_;
    std::mutex mutex_;
    std::vector<Slot> slots_;
    std::atomic<int> numAddressed_ { 0 };
    uint32_t loadSerial_ = 0;
};

} // namespace batteur::lv2
