#include "FileReadingHelpers.h"
#include "MathHelpers.h"
#include "MidiHelpers.h"
#include <algorithm>

std::optional<double> getQuarterPerBars(const fmidi_event_t& evt)
{
    // Numerator, then the denominator as a power of 2 (up to 64th notes)
    if (evt.datalen < 3 || evt.data[0] != 0x58)
        return {};

    const int numerator { evt.data[1] };
    const int denominatorPower { evt.data[2] };
    if (numerator == 0 || denominatorPower > 6)
        return {};

    return numerator * 4.0 / (1 << denominatorPower);
}

std::optional<double> getSecondsPerQuarter(const fmidi_event_t& evt)
{
    if (evt.datalen != 4 || evt.data[0] != 0x51)
        return {};

    const uint8_t* d24 = &evt.data[1];
    const uint32_t tempo = (d24[0] << 16) | (d24[1] << 8) | d24[2];
    if (tempo == 0)
        return {};

    return 1e-6 * tempo;
}

// "bars": how many bars a sequence lasts, MIDI files being cut after them
tl::expected<unsigned, ReadingError> readBars(const nlohmann::json& json)
{
    const auto bars = json.find("bars");
    if (bars == json.end())
        return 0u;

    if (!bars->is_number_unsigned())
        return tl::make_unexpected(ReadingError::WrongBars);

    if (bars->get<unsigned>() == 0)
        return tl::make_unexpected(ReadingError::ZeroBars);

    return bars->get<unsigned>();
}

tl::expected<batteur::Sequence, ReadingError> readSequenceFromFile(const nlohmann::json& json, const fs::path& rootDirectory, unsigned bars)
{
    fs::path filepath = rootDirectory / json["filename"].get<std::string>();

    fmidi_smf_u midiFile { fmidi_smf_file_read(filepath.string().c_str()) };
    if (!midiFile) {
        return tl::make_unexpected(ReadingError::MidiFileError);
    }
    batteur::Sequence returned;

    const auto ib = json.find("ignore_bars");
    if (ib != json.end() && !ib->is_number_unsigned())
        return tl::make_unexpected(ReadingError::WrongIgnoreBars);
    const unsigned ignoreBars { ib == json.end() ? 0 : ib->get<unsigned>() };

    const auto updateIgnored = [ignoreBars] (double qpb) -> double {
        return qpb * ignoreBars;
    };

    const auto updateEnd = [ignoreBars, bars] (double qpb) -> double {
        if (bars > 0)
            return qpb * (ignoreBars + bars);
        else
            return 0.0;
    };

    const auto findLastNoteOn = [&returned](uint8_t number, double time) -> void {
        for (auto it = returned.rbegin(); it != returned.rend(); ++it) {
            if (it->number == number) {
                it->duration = max(0.0, time - it->timestamp);
                return;
            }
        }
    };

    fmidi_seq_u midiSequencer { fmidi_seq_new(midiFile.get()) };
    fmidi_seq_event_t event;
    double quarterPerBars { 4.0 };
    double secondsPerQuarter { 0.5 };
    auto ignoredQuarters = updateIgnored(quarterPerBars);
    auto fileEnd = updateEnd(quarterPerBars);
    while (fmidi_seq_next_event(midiSequencer.get(), &event)) {
        const auto& evt = event.event;
        switch (evt->type) {
        case (fmidi_event_meta):
            if (auto qpb = getQuarterPerBars(*evt)) {
                quarterPerBars = *qpb;
                ignoredQuarters = updateIgnored(quarterPerBars);
                fileEnd = updateEnd(quarterPerBars);
            } else if (auto spq = getSecondsPerQuarter(*evt)) {
                secondsPerQuarter = *spq;
            }
            break;
        case (fmidi_event_message):
            // go to the next process step
            break;
        default:
            // Ignore other messages
            continue;
        }

        const double timeInQuarters = event.time / secondsPerQuarter;
        
        if (timeInQuarters < ignoredQuarters)
            continue;

        if (fileEnd > 0.0 && timeInQuarters > fileEnd)
            break;

        switch (midi::status(evt->data[0])) {
        case midi::noteOff:
            findLastNoteOn(evt->data[1], timeInQuarters);
            break;
        case midi::noteOn:
            // It's a note-off
            if (evt->data[2] == 0) {
                findLastNoteOn(evt->data[1], timeInQuarters);
                break;
            }

            // It's a real note-on
            returned.push_back({ timeInQuarters, 0.0, evt->data[1], ((float)evt->data[2]) / 127.0f });
            break;
        default:
            break;
        }
    }

    if (returned.empty())
        return tl::make_unexpected(ReadingError::NoDataRead);

    for (auto& note : returned) {
        note.timestamp -= ignoredQuarters;
    }

#if 0
    DBG("Note NUM: TIME (DURATION)");
    for (auto& note : returned) {
        DBG("Note " << +note.number 
            << ": " << note.timestamp
            << "(" << note.duration << ")");
    }
#endif
    return returned;
}

namespace {

tl::expected<uint8_t, ReadingError> parseMidiNoteNumber(const nlohmann::json& field)
{
    if (field.is_number_unsigned()) {
        const auto value = field.get<uint64_t>();
        if (value <= 127)
            return static_cast<uint8_t>(value);
    } else if (field.is_number_integer()) {
        const auto value = field.get<int64_t>();
        if (value >= 0 && value <= 127)
            return static_cast<uint8_t>(value);
    }

    return tl::make_unexpected(ReadingError::WrongNoteNumber);
}

}

tl::expected<batteur::Note, ReadingError> parseNoteObject(const nlohmann::json& note)
{
    const auto timeField = note.find("time");
    if (timeField == note.end() || !timeField->is_number())
        return tl::make_unexpected(ReadingError::WrongTimeFormat);

    const auto time = timeField->get<double>();
    if (time < 0.0)
        return tl::make_unexpected(ReadingError::WrongTimeFormat);

    const auto durationField = note.find("duration");
    if (durationField == note.end() || !durationField->is_number())
        return tl::make_unexpected(ReadingError::WrongNoteDuration);

    const auto duration = durationField->get<double>();
    if (duration < 0.0)
        return tl::make_unexpected(ReadingError::WrongNoteDuration);

    const auto numberField = note.find("number");
    if (numberField == note.end())
        return tl::make_unexpected(ReadingError::WrongNoteNumber);

    const auto number = parseMidiNoteNumber(*numberField);
    if (!number)
        return tl::make_unexpected(number.error());

    const auto valueField = note.find("velocity");
    if (valueField == note.end() || !valueField->is_number())
        return tl::make_unexpected(ReadingError::WrongNoteValue);

    const auto value = valueField->get<float>();

    return batteur::Note { time, duration, *number, value };
}

tl::expected<batteur::Note, ReadingError> parseNoteArray(const nlohmann::json& note)
{
    if (note.size() != 4)
        return tl::make_unexpected(ReadingError::WrongNoteListFormat);

    if (!note[0].is_number())
        return tl::make_unexpected(ReadingError::WrongTimeFormat);

    const auto time = note[0].get<double>();
    if (time < 0.0)
        return tl::make_unexpected(ReadingError::WrongTimeFormat);

    if (!note[1].is_number())
        return tl::make_unexpected(ReadingError::WrongNoteDuration);

    const auto duration = note[1].get<double>();
    if (duration < 0.0)
        return tl::make_unexpected(ReadingError::WrongNoteDuration);

    const auto number = parseMidiNoteNumber(note[2]);
    if (!number)
        return tl::make_unexpected(number.error());

    if (!note[3].is_number())
        return tl::make_unexpected(ReadingError::WrongNoteValue);

    const auto value = note[3].get<float>();

    return batteur::Note { time, duration, *number, value };
}

tl::expected<batteur::Sequence, ReadingError> readSequenceFromNoteList(const nlohmann::json& notes)
{
    if (!notes.is_array())
        return tl::make_unexpected(ReadingError::WrongNoteListFormat);

    batteur::Sequence returned;

    for (auto& note: notes) {
        auto parsed = [&]() -> tl::expected<batteur::Note, ReadingError> {
            if (note.is_object())
                return parseNoteObject(note);
            if (note.is_array())
                return parseNoteArray(note);
            return tl::make_unexpected(ReadingError::WrongNoteListFormat);
        }();

        if (!parsed.has_value())
            return tl::make_unexpected(parsed.error());

        returned.push_back(*parsed);
    }

    if (returned.empty())
        return tl::make_unexpected(ReadingError::NoDataRead);

    const auto timestampComparator = [](const batteur::Note& lhs, const batteur::Note& rhs) {
        return lhs.timestamp < rhs.timestamp;
    };
    std::sort(returned.begin(), returned.end(), timestampComparator);

    return returned;
}

tl::expected<batteur::Sequence, ReadingError> readSequence(const nlohmann::json& json, const fs::path& rootDirectory)
{
    if (!json.is_object())
        return tl::make_unexpected(ReadingError::NotPresent);

    const auto bars = readBars(json);
    if (!bars)
        return tl::make_unexpected(bars.error());

    tl::expected<batteur::Sequence, ReadingError> sequence;
    if (json.contains("filename"))
        sequence = readSequenceFromFile(json, rootDirectory, *bars);
    else if (json.contains("notes"))
        sequence = readSequenceFromNoteList(json["notes"]);
    else
        return tl::make_unexpected(ReadingError::NotPresent);

    if (sequence)
        sequence->bars = *bars;

    return sequence;
}

tl::expected<batteur::Sequence, ReadingError> readSequenceByName(const nlohmann::json& json, const fs::path& rootDirectory, const std::string& name)
{
    if (json.is_null())
        return tl::make_unexpected(ReadingError::NotPresent);

    if (name.empty())
        return tl::make_unexpected(ReadingError::NotPresent);

    const auto sequence = json.find(name);
    if (sequence == json.end())
        return tl::make_unexpected(ReadingError::NotPresent);
    
    return readSequence(*sequence, rootDirectory);    
}

tl::expected<batteur::Accent, ReadingError> readAccent(const nlohmann::json& json)
{
    if (!json.is_object())
        return tl::make_unexpected(ReadingError::NotPresent);

    const auto number = json.find("number");
    if (number == json.end())
        return tl::make_unexpected(ReadingError::NotPresent);

    const auto parsedNumber = parseMidiNoteNumber(*number);
    if (!parsedNumber)
        return tl::make_unexpected(parsedNumber.error());

    batteur::Accent accent { *parsedNumber };
    const auto velocity = json.find("velocity");
    if (velocity != json.end()) {
        if (!velocity->is_number())
            return tl::make_unexpected(ReadingError::WrongNoteValue);

        accent.velocity = velocity->get<float>();
        if (!(accent.velocity > 0.0f && accent.velocity <= 1.0f))
            return tl::make_unexpected(ReadingError::WrongNoteValue);
    }

    return accent;
}

tl::expected<double, BPMError> checkBPM(const nlohmann::json& bpm)
{
    if (bpm.is_null())
        return tl::make_unexpected(BPMError::NotPresent);

    if (!bpm.is_number())
        return tl::make_unexpected(BPMError::NotANumber);

    const auto b = bpm.get<double>();

    if (b <= 0.0)
        return tl::make_unexpected(BPMError::Negative);

    return b;
}

tl::expected<double, QuartersPerBarError> checkQuartersPerBar(const nlohmann::json& qpb)
{
    if (qpb.is_null())
        return tl::make_unexpected(QuartersPerBarError::NotPresent);

    if (!qpb.is_number())
        return tl::make_unexpected(QuartersPerBarError::NotANumber);

    const auto q = qpb.get<double>();

    if (q == 0)
        return tl::make_unexpected(QuartersPerBarError::Zero);
    else if (q < 0)
        return tl::make_unexpected(QuartersPerBarError::Negative);

    return q;
}