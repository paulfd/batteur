#include "MidiMapper.h"

namespace batteur::standalone {

namespace {

    constexpr const char* kControlKeys[4] = { "main", "accent", "break", "tap" };
    constexpr const char* kNoteNames[12] = { "C", "C\u266f", "D", "D\u266f", "E", "F", "F\u266f", "G", "G\u266f", "A", "A\u266f", "B" };

} // namespace

MidiMapper::MidiMapper()
{
    mappings_[static_cast<size_t>(Control::Main)] = Mapping { Type::CC, 64, -1 };
}

std::string MidiMapper::describe(const std::optional<Mapping>& mapping)
{
    if (!mapping)
        return "Not set";

    std::string name;
    if (mapping->type == Type::CC) {
        name = "CC " + std::to_string(mapping->number);
        if (mapping->number == 64)
            name += " (sustain)";
    } else {
        const int octave = static_cast<int>(mapping->number) / 12 - 1;
        name = std::string("Note ") + kNoteNames[mapping->number % 12] + std::to_string(octave);
    }

    if (mapping->channel < 0)
        return name;

    return name + ", channel " + std::to_string(mapping->channel + 1);
}

std::optional<MidiMapper::Mapping> MidiMapper::mapping(Control control) const noexcept
{
    const auto idx = static_cast<size_t>(control);
    if (idx >= mappings_.size())
        return std::nullopt;

    return mappings_[idx];
}

void MidiMapper::setMapping(Control control, std::optional<Mapping> mapping) noexcept
{
    const auto idx = static_cast<size_t>(control);
    if (idx >= mappings_.size())
        return;

    // A message only acts on one switch (conflict stealing, matching web/site/midi.js).
    if (mapping) {
        for (size_t i = 0; i < mappings_.size(); ++i) {
            auto& cur = mappings_[i];
            if (cur && cur->type == mapping->type && cur->number == mapping->number
                && (cur->channel < 0 || cur->channel == mapping->channel)) {
                cur.reset();
            }
        }
    }
    mappings_[idx] = mapping;
    learning_.reset();
}

void MidiMapper::clearMapping(Control control) noexcept
{
    setMapping(control, std::nullopt);
}

std::string MidiMapper::lastMessage() const
{
    return lastIncoming_ ? describe(lastIncoming_) : std::string();
}

MidiMapper::HandleResult MidiMapper::handleMessage(
    const uint8_t data[3], std::array<Trigger, 4>& outTriggers, size_t& outCount) noexcept
{
    outCount = 0;
    const uint8_t kind = static_cast<uint8_t>(data[0] & 0xf0);
    const int channel = static_cast<int>(data[0] & 0x0f);
    const uint8_t number = static_cast<uint8_t>(data[1] & 0x7f);
    const uint8_t value = static_cast<uint8_t>(data[2] & 0x7f);

    Type type;
    bool pressed = false;
    if (kind == 0x90 || kind == 0x80) {
        type = Type::Note;
        pressed = (kind == 0x90 && value > 0);
    } else if (kind == 0xb0) {
        type = Type::CC;
        pressed = (value >= 64);
    } else {
        return {};
    }

    ++activityCount_;
    if (pressed) {
        const Mapping incoming { type, number, channel };
        lastIncoming_ = incoming;
        if (learning_) {
            setMapping(*learning_, incoming);
            return { true, true };
        }
    }

    for (size_t i = 0; i < mappings_.size(); ++i) {
        const auto& m = mappings_[i];
        if (m && m->type == type && m->number == number && (m->channel < 0 || m->channel == channel))
            outTriggers[outCount++] = { static_cast<Control>(i), pressed };
    }
    return { outCount > 0, false };
}

nlohmann::json MidiMapper::toJson() const
{
    nlohmann::json obj = nlohmann::json::object();
    for (size_t i = 0; i < mappings_.size(); ++i) {
        if (!mappings_[i]) {
            obj[kControlKeys[i]] = nullptr;
        } else {
            obj[kControlKeys[i]] = {
                { "type", mappings_[i]->type == Type::CC ? "cc" : "note" },
                { "number", mappings_[i]->number },
                { "channel", mappings_[i]->channel >= 0 ? nlohmann::json(mappings_[i]->channel) : nlohmann::json(nullptr) },
            };
        }
    }
    return obj;
}

void MidiMapper::fromJson(const nlohmann::json& json)
{
    if (!json.is_object())
        return;

    for (size_t i = 0; i < mappings_.size(); ++i) {
        const auto it = json.find(kControlKeys[i]);
        if (it == json.end())
            continue;

        if (it->is_null()) {
            mappings_[i].reset();
            continue;
        }
        if (!it->is_object())
            continue;

        const auto typeIt = it->find("type");
        const auto numIt = it->find("number");
        if (typeIt == it->end() || !typeIt->is_string() || numIt == it->end() || !numIt->is_number_integer())
            continue;

        Mapping m;
        const std::string t = typeIt->get<std::string>();
        if (t == "cc")
            m.type = Type::CC;
        else if (t == "note")
            m.type = Type::Note;
        else
            continue;

        const int num = numIt->get<int>();
        if (num < 0 || num > 127)
            continue;

        m.number = static_cast<uint8_t>(num);
        const auto chIt = it->find("channel");
        if (chIt != it->end() && chIt->is_number_integer()) {
            const int ch = chIt->get<int>();
            m.channel = (ch >= 0 && ch < 16) ? ch : -1;
        } else {
            m.channel = -1;
        }
        mappings_[i] = m;
    }
}

} // namespace batteur::standalone
