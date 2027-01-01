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
        // The sliders, which only controllers move
        Busyness = 4,
        Intensity = 5,
        Tightness = 6,
        kCount = 7
    };
    static constexpr size_t kNumControls = static_cast<size_t>(Control::kCount);

    static constexpr bool isSlider(Control control) noexcept { return control >= Control::Busyness && control < Control::kCount; }

    enum class Type : uint8_t {
        Note = 0,
        CC = 1
    };

    struct Mapping {
        Type type = Type::CC;
        uint8_t number = 64;
        int channel = -1; // -1 = any channel, 0..15 = specific channel
        // The positions of a slider at both ends of its controller, in percent. The first can be the highest.
        int from = -100;
        int to = 100;

        bool operator==(const Mapping& other) const noexcept
        {
            return type == other.type && number == other.number && channel == other.channel;
        }
    };

    struct Trigger {
        Control control = Control::Main;
        bool pressed = false;
        float position = 0.0f; // Of a slider, from -1 to 1
    };
    using Triggers = std::array<Trigger, kNumControls>;

    struct HandleResult {
        bool matched = false; // consumed by learn or a trigger mapping
        bool learned = false; // MIDI learn just completed
    };

    MidiMapper();

    static std::string describe(const std::optional<Mapping>& mapping);

    std::optional<Mapping> mapping(Control control) const noexcept;
    void setMapping(Control control, std::optional<Mapping> mapping) noexcept;
    void clearMapping(Control control) noexcept;
    /// For a slider that has a mapping
    void setRange(Control control, int from, int to) noexcept;

    void beginLearn(Control control) noexcept { learning_ = control; }
    void cancelLearn() noexcept { learning_.reset(); }
    std::optional<Control> learning() const noexcept { return learning_; }

    /// Processes a raw MIDI message without allocating or formatting strings.
    HandleResult handleMessage(const uint8_t data[3], Triggers& outTriggers, size_t& outCount) noexcept;

    std::string lastMessage() const;
    size_t activityCount() const noexcept { return activityCount_; }

    nlohmann::json toJson() const;
    void fromJson(const nlohmann::json& json);

private:
    std::array<std::optional<Mapping>, kNumControls> mappings_ {};
    std::optional<Control> learning_;
    std::optional<Mapping> lastIncoming_;
    size_t activityCount_ = 0;
};

} // namespace batteur::standalone
