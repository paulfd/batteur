#include "ModHmi.h"
#include "Ports.h"
#include <algorithm>

namespace batteur::lv2 {
namespace {

    MOD_HMI_LED_Colour ledColourForStatus(plugin::Status status) noexcept
    {
        switch (status) {
        case plugin::Status::Stopped: return MOD_HMI_LED_Colour_Off;
        case plugin::Status::Intro: return MOD_HMI_LED_Colour_Cyan;
        case plugin::Status::Playing: return MOD_HMI_LED_Colour_Green;
        case plugin::Status::Fill: return MOD_HMI_LED_Colour_Yellow;
        case plugin::Status::Next: return MOD_HMI_LED_Colour_Blue;
        case plugin::Status::Ending: return MOD_HMI_LED_Colour_Red;
        }

        return MOD_HMI_LED_Colour_Off;
    }

    int ledBlinkForStatus(plugin::Status status) noexcept
    {
        switch (status) {
        case plugin::Status::Fill:
        case plugin::Status::Next:
            return MOD_HMI_LED_Blink_Mid;
        case plugin::Status::Ending:
            return MOD_HMI_LED_Blink_Fast;
        default:
            return MOD_HMI_LED_Blink_None;
        }
    }

    std::string valueForMain(const HmiSnapshot& snap)
    {
        if (snap.status == plugin::Status::Stopped)
            return snap.partTotal > 0 ? "Ready" : "No beat";

        if (snap.mainHeld && snap.partTotal > 1
            && (snap.status == plugin::Status::Playing || snap.status == plugin::Status::Fill)) {
            if (snap.holdAction == plugin::HoldAction::Cancel)
                return "Cancel";

            if (snap.holdAction == plugin::HoldAction::SwitchPart && snap.holdTargetPart >= 0) {
                std::string label = "> " + std::to_string(snap.holdTargetPart + 1) + "/" + std::to_string(snap.partTotal);
                if (!snap.holdTargetName.empty())
                    label += " " + snap.holdTargetName;

                return label;
            }
        }

        if (snap.status == plugin::Status::Playing && snap.partTotal > 0) {
            std::string label = std::to_string(snap.partIndex + 1) + "/" + std::to_string(snap.partTotal);
            if (!snap.partName.empty())
                label += " " + snap.partName;

            return label;
        }

        return plugin::statusName(snap.status);
    }

} // namespace

ModHmi::ModHmi(MOD_HMI_WidgetControl* widget)
    : widget_(widget)
    , slots_(PORT_COUNT)
{
}

void ModHmi::updateSlot(uint32_t port, const HmiSnapshot& snap)
{
    Slot& slot = slots_[port];
    if (!slot.addressing || !widget_)
        return;

    MOD_HMI_LED_Colour colour = MOD_HMI_LED_Colour_Off;
    int blink = MOD_HMI_LED_Blink_None;
    std::string value;
    float indicator = -1.0f;

    if (port == PORT_MAIN) {
        colour = ledColourForStatus(snap.status);
        blink = ledBlinkForStatus(snap.status);
        if (snap.mainHeld && snap.partTotal > 1
            && (snap.status == plugin::Status::Playing || snap.status == plugin::Status::Fill)) {
            if (snap.holdAction == plugin::HoldAction::SwitchPart) {
                colour = (snap.holdTier % 2 == 1) ? MOD_HMI_LED_Colour_Blue : MOD_HMI_LED_Colour_Cyan;
                blink = MOD_HMI_LED_Blink_Mid;
            } else if (snap.holdAction == plugin::HoldAction::Cancel) {
                colour = MOD_HMI_LED_Colour_Off;
                blink = MOD_HMI_LED_Blink_None;
            }
        }
        value = valueForMain(snap);
        if (snap.timeNum > 0) {
            indicator = snap.status == plugin::Status::Stopped
                ? 0.0f
                : std::clamp(snap.barPosition / static_cast<float>(snap.timeNum), 0.0f, 1.0f);
        }
    } else if (port == PORT_ACCENT) {
        colour = snap.status == plugin::Status::Stopped ? MOD_HMI_LED_Colour_Off : MOD_HMI_LED_Colour_Yellow;
        value = "Accent";
    } else if (port == PORT_BREAK) {
        colour = snap.status == plugin::Status::Fill ? MOD_HMI_LED_Colour_Yellow : MOD_HMI_LED_Colour_Off;
        value = "Break";
    } else {
        return;
    }

    if ((slot.caps & MOD_HMI_AddressingCapability_LED) && widget_->set_led_with_blink
        && (colour != slot.colour || blink != slot.blink)) {
        widget_->set_led_with_blink(widget_->handle, slot.addressing, colour, blink, 0);
        slot.colour = colour;
        slot.blink = blink;
    }

    if ((slot.caps & MOD_HMI_AddressingCapability_Value) && widget_->set_value && value != slot.value) {
        widget_->set_value(widget_->handle, slot.addressing, value.c_str());
        slot.value = value;
    }

    if ((slot.caps & MOD_HMI_AddressingCapability_Indicator) && widget_->set_indicator
        && indicator >= 0.0f && indicator != slot.indicator) {
        widget_->set_indicator(widget_->handle, slot.addressing, indicator);
        slot.indicator = indicator;
    }
}

void ModHmi::address(uint32_t port, MOD_HMI_Addressing addressing, const MOD_HMI_AddressingInfo* info, const HmiSnapshot& snap)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (port >= slots_.size())
        return;

    if (numAddressed_.load(std::memory_order_relaxed) == 0)
        loadSerial_ = snap.loadSerial;

    if (!slots_[port].addressing)
        numAddressed_.fetch_add(1, std::memory_order_release);

    slots_[port] = {
        addressing,
        info ? static_cast<uint32_t>(info->caps) : 0u,
        MOD_HMI_LED_Colour_Off,
        0,
        {},
        -1.0f
    };
    updateSlot(port, snap);
}

void ModHmi::unaddress(uint32_t port)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (port >= slots_.size() || !slots_[port].addressing)
        return;

    numAddressed_.fetch_sub(1, std::memory_order_release);
    slots_[port] = {};
}

void ModHmi::update(const HmiSnapshot& snap)
{
    std::lock_guard<std::mutex> lock(mutex_);
    MOD_HMI_Addressing anyAddressing = nullptr;
    for (uint32_t port = 0; port < slots_.size(); ++port) {
        updateSlot(port, snap);
        if (!anyAddressing)
            anyAddressing = slots_[port].addressing;
    }

    if (snap.loadSerial == loadSerial_ || !anyAddressing || !widget_)
        return;

    loadSerial_ = snap.loadSerial;
    const bool canPopup = widget_->size >= MOD_HMI_WIDGETCONTROL_SIZE_POPUP_MESSAGE && widget_->popup_message;
    if (canPopup && snap.hasError && !snap.errorMessage.empty()) {
        widget_->popup_message(
            widget_->handle, anyAddressing, MOD_HMI_Popup_Style_Normal, "Batteur", snap.errorMessage.c_str());
    }
}

} // namespace batteur::lv2
