#pragma once

#include <array>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace batteur::standalone {

/**
 * @brief Exact C++ port of web/site/midi.js:
 *        default CC 64 -> Main switch, learn/cancel/clear, conflict stealing,
 *        channel matching (-1 = any), and JSON serialization.
 */
class MidiMapper {
public:
    enum class Control : int {
        Main = 0,
        Accent = 1,
        Break = 2,
        Tap = 3,
        kCount = 4
    };

    enum class Type : uint8_t {
        Note = 0,
        CC = 1
    };

    struct Mapping {
        Type type = Type::CC;
        uint8_t number = 64;
        int channel = -1; // -1 = any channel, 0..15 = specific channel

        bool operator==(const Mapping& other) const noexcept
        {
            return type == other.type && number == other.number && channel == other.channel;
        }
    };

    struct Trigger {
        Control control = Control::Main;
        bool pressed = false;
    };

    MidiMapper();

    static std::string describe(const std::optional<Mapping>& mapping);

    std::optional<Mapping> mapping(Control control) const noexcept;
    void setMapping(Control control, std::optional<Mapping> mapping);
    void clearMapping(Control control);

    void beginLearn(Control control) noexcept { learning_ = control; }
    void cancelLearn() noexcept { learning_.reset(); }
    std::optional<Control> learning() const noexcept { return learning_; }

    /// Processes a raw MIDI message. Returns true if the message was a note/CC
    /// event relevant to mappings (filling `outTriggers` if any switch matched).
    bool handleMessage(const uint8_t data[3], std::array<Trigger, 4>& outTriggers, size_t& outCount);

    const std::string& lastMessage() const noexcept { return lastMessage_; }
    size_t activityCount() const noexcept { return activityCount_; }

    nlohmann::json toJson() const;
    void fromJson(const nlohmann::json& json);

private:
    std::array<std::optional<Mapping>, static_cast<size_t>(Control::kCount)> mappings_ {};
    std::optional<Control> learning_;
    std::string lastMessage_;
    size_t activityCount_ = 0;
};

} // namespace batteur::standalone
