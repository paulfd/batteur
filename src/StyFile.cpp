#include "BeatDescription.h"
#include "FileReadingHelpers.h"
#include "MathHelpers.h"
#include "MidiHelpers.h"
#include <fmidi/fmidi.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace {

// In SFF/SFF2 style files the rhythm parts live on MIDI channels 9 and 10
// (1-based): channel 10 is the "Rhythm Main" drum kit (also the GM drum
// channel) and channel 9 is the "Rhythm Sub" percussion part.
constexpr uint8_t rhythmSubChannel { 8 };  // zero-based
constexpr uint8_t rhythmMainChannel { 9 }; // zero-based

enum class StySectionKind {
    None,
    Intro,
    Main,
    Fill,
    Ending
};

struct StySection {
    StySectionKind kind { StySectionKind::None };
    std::string name;
    char label { 0 };
    char fillFrom { 0 };
    double startQuarter { 0.0 };
    batteur::Sequence notes;
};

std::string trim(const std::string& text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};

    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::string lowercased(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool startsWith(const std::string& lowerText, const char* prefix)
{
    return lowerText.compare(0, std::strlen(prefix), prefix) == 0;
}

char trailingLetter(const std::string& text)
{
    const auto trimmed = trim(text);
    if (trimmed.empty())
        return 0;

    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(trimmed.back())));
    return (c >= 'A' && c <= 'D') ? c : 0;
}

// Classify a marker text into a style section. Yamaha sections are named
// "Intro A".."Intro C", "Main A".."Main D", "Ending A".."Ending C" and
// "Fill In AA".."Fill In DD" (the second letter is the destination section,
// "Fill In BA" being the Break); older styles use single-letter "Fill In A".
StySection classifyMarker(const std::string& rawText)
{
    StySection section;
    section.name = trim(rawText);
    const auto text = lowercased(section.name);

    if (startsWith(text, "intro")) {
        section.kind = StySectionKind::Intro;
        section.label = trailingLetter(section.name);
    } else if (startsWith(text, "main")) {
        section.kind = StySectionKind::Main;
        section.label = trailingLetter(section.name);
    } else if (startsWith(text, "ending")) {
        section.kind = StySectionKind::Ending;
        section.label = trailingLetter(section.name);
    } else if (startsWith(text, "fill in")) {
        section.kind = StySectionKind::Fill;
        const auto rest = trim(section.name.substr(std::strlen("fill in")));
        const auto letters = lowercased(rest);
        const auto firstLetter = letters.find_first_of("abcd");
        if (firstLetter != std::string::npos) {
            section.fillFrom = static_cast<char>(std::toupper(static_cast<unsigned char>(letters[firstLetter])));
        }
    }

    return section;
}

void closeNote(batteur::Sequence& notes, uint8_t number, double time)
{
    for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
        if (it->number == number) {
            // Style drum hits are one-shots gated at a few ticks; keep a small
            // minimum duration so note-off never lands on the same tick as
            // the note-on (which can mute the hit in some samplers)
            it->duration = max(0.05, time - it->timestamp);
            return;
        }
    }
}

// Fold the sub-35 percussion notes that Yamaha style drum kits use into the GM
// percussion range 35..81, so that strict-GM drum kits play a proper groove.
// Notes already in the GM range (kick 36, snare 38, hats 42, toms, cymbals...)
// pass through unchanged. The style's own drum kit is not recorded in the
// file, so the low notes are folded by their usual role in Yamaha rock/pop
// kits (kick family on the downbeats, accented snare on 2 and 4).
uint8_t remapPercussionNote(uint8_t note)
{
    if (note >= 35 && note <= 81)
        return note;

    switch (note) {
    case 13: return 35; // surdo mute (ghost kick) -> acoustic bass drum
    case 14:
    case 15: return 36; // kick family -> bass drum
    case 16:
    case 27: return 38; // snare family -> acoustic snare
    case 28: return 39; // slap -> hand clap
    case 17:
    case 18:
    case 29: return 37; // scratch/stick -> side stick
    case 30: return 81; // scratch pull -> open triangle
    case 21: return 45; // low tom pulse -> low tom
    case 19:
    case 31:
    case 34: return 76; // sticks / metronome bell -> hi wood block
    case 20:
    case 32:
    case 33: return 77; // square / metronome click -> low wood block
    case 84: return 81; // bell tree -> open triangle
    default: return note;
    }
}

uint32_t readU32be(const std::vector<char>& data, size_t pos)
{
    return (static_cast<uint32_t>(static_cast<uint8_t>(data[pos])) << 24)
        | (static_cast<uint32_t>(static_cast<uint8_t>(data[pos + 1])) << 16)
        | (static_cast<uint32_t>(static_cast<uint8_t>(data[pos + 2])) << 8)
        | static_cast<uint32_t>(static_cast<uint8_t>(data[pos + 3]));
}

// SFF2 styles append a CASM section after the MIDI data. Its Ctb2 entries name
// the part assigned to each channel ("MainDrum", "AddDrum", "Bass", ...), which
// is authoritative for finding the rhythm channels. Returns false when the
// file has no CASM drum entries (e.g. SFF1 styles), in which case the caller
// falls back to channel heuristics.
bool findCasmPercussionChannels(const fs::path& file, std::array<bool, 16>& channels)
{
    std::ifstream stream { file, std::ios::binary };
    if (!stream)
        return false;

    const std::vector<char> data { std::istreambuf_iterator<char>(stream), {} };
    if (data.size() < 8)
        return false;

    size_t pos = 0;
    while (pos + 4 <= data.size() && std::memcmp(data.data() + pos, "CASM", 4) != 0)
        ++pos;

    if (pos + 4 > data.size())
        return false;

    pos += 4;
    if (pos + 4 > data.size())
        return false;

    const size_t end = std::min(data.size(), pos + 4 + readU32be(data, pos));
    pos += 4;

    bool found = false;
    while (pos + 8 <= end && std::memcmp(data.data() + pos, "CSEG", 4) == 0) {
        pos += 4;
        const size_t csegEnd = std::min(end, pos + 4 + readU32be(data, pos));
        pos += 4;

        while (pos + 8 <= csegEnd) {
            const char* entryType = data.data() + pos;
            pos += 4;
            const uint32_t entryLen = readU32be(data, pos);
            pos += 4;

            if (pos + entryLen > data.size())
                break;

            if (std::memcmp(entryType, "Ctb2", 4) == 0 && entryLen >= 10) {
                const uint8_t sourceChannel = static_cast<uint8_t>(data[pos]);
                std::string name(data.data() + pos + 1, 8);
                const auto first = name.find_first_not_of(" \t\r\n");
                const auto last = name.find_last_not_of(" \t\r\n");
                if (first != std::string::npos)
                    name = lowercased(name.substr(first, last - first + 1));
                else
                    name.clear();

                if (name.find("drum") != std::string::npos) {
                    channels[sourceChannel & 0x0F] = true;
                    found = true;
                }
            }

            pos += entryLen;
        }
    }

    return found;
}

} // anonymous namespace

namespace batteur {

std::unique_ptr<BeatDescription> BeatDescription::buildFromStyFile(const fs::path& file, std::error_code& error)
{
    if (!fs::exists(file)) {
        error = BeatDescriptionError::NonexistentFile;
        return {};
    }

    fmidi_smf_u midiFile { fmidi_smf_file_read(file.string().c_str()) };
    if (!midiFile) {
        error = BeatDescriptionError::InvalidStyleFile;
        return {};
    }

    // Collect the events first: the percussion channels and the main tempo
    // are decided from global statistics before the sections are built.
    struct TimedEvent {
        double time; // seconds, from the sequencer's tempo map
        const fmidi_event_t* event;
    };
    std::vector<TimedEvent> events;
    {
        fmidi_seq_u midiSequencer { fmidi_seq_new(midiFile.get()) };
        fmidi_seq_event_t event;
        while (fmidi_seq_next_event(midiSequencer.get(), &event))
            events.push_back({ event.time, event.event });
    }
    if (events.empty()) {
        error = BeatDescriptionError::InvalidStyleFile;
        return {};
    }

    std::string styleName;
    unsigned quarterPerBars { 4 };
    int signatureNum { 4 };
    int signatureDenom { 4 };
    constexpr double defaultSecondsPerQuarter { 0.5 }; // 120 bpm
    std::vector<std::pair<double, double>> tempoMap; // (time in seconds, seconds per quarter)

    struct ChannelStats {
        unsigned noteOns { 0 };
        unsigned drumRangeNotes { 0 }; // note-ons in the GM percussion range 35..81
        unsigned pitchBends { 0 };
        float sumVelocity { 0.0f };
    };
    std::array<ChannelStats, 16> channelStats {};

    for (const auto& [time, evt] : events) {
        if (evt->type == fmidi_event_meta) {
            if (auto qpb = getQuarterPerBars(*evt)) {
                quarterPerBars = static_cast<unsigned>(*qpb);
                signatureNum = evt->data[1];
                signatureDenom = 1 << evt->data[2];
            } else if (auto spq = getSecondsPerQuarter(*evt)) {
                tempoMap.push_back({ time, *spq });
            } else if (evt->data[0] == 0x03 && evt->datalen > 1 && styleName.empty()) {
                // Track name: the style name follows the SFF marker
                const std::string text(reinterpret_cast<const char*>(&evt->data[1]), evt->datalen - 1);
                const auto name = trim(text);
                const auto lowered = lowercased(name);
                if (!name.empty() && !startsWith(lowered, "sff") && lowered != "sint")
                    styleName = name;
            }
            continue;
        }

        if (evt->type != fmidi_event_message)
            continue;

        auto& stats = channelStats[midi::channel(evt->data[0])];
        switch (midi::status(evt->data[0])) {
        case midi::noteOn:
            if (evt->data[2] != 0) {
                ++stats.noteOns;
                if (evt->data[1] >= 35 && evt->data[1] <= 81)
                    ++stats.drumRangeNotes;
                stats.sumVelocity += evt->data[2] / 127.0f;
            }
            break;
        case midi::pitchBend:
            ++stats.pitchBends;
            break;
        default:
            break;
        }
    }

    // The main tempo is the one that stays in effect the longest; ritardando
    // and other tempo changes at the end of a section must not win.
    double mainSecondsPerQuarter { defaultSecondsPerQuarter };
    if (!tempoMap.empty()) {
        const double endTime = events.back().time;
        double bestSpan = -1.0;
        for (size_t i = 0; i < tempoMap.size(); ++i) {
            const double nextTime = (i + 1 < tempoMap.size()) ? tempoMap[i + 1].first : endTime;
            const double span = nextTime - tempoMap[i].first;
            if (span > bestSpan) {
                bestSpan = span;
                mainSecondsPerQuarter = tempoMap[i].second;
            }
        }
    }

    // Percussion channels: when the file carries a CASM section (SFF2 "pro"
    // styles) it names the drum parts and is authoritative; otherwise fall
    // back to the two SFF rhythm channels by convention plus any other
    // channel whose note-ons are mostly in the GM percussion range and which
    // never bends pitch (accompaniment parts do).
    std::array<bool, 16> isPercussionChannel {};
    std::array<bool, 16> casmChannels {};
    if (findCasmPercussionChannels(file, casmChannels)) {
        isPercussionChannel = casmChannels;
        isPercussionChannel[rhythmSubChannel] = true;
        isPercussionChannel[rhythmMainChannel] = true;
    } else {
        isPercussionChannel[rhythmSubChannel] = true;
        isPercussionChannel[rhythmMainChannel] = true;
        constexpr unsigned minNoteOnsForDetection { 8 };
        for (unsigned channel = 0; channel < channelStats.size(); ++channel) {
            const auto& stats = channelStats[channel];
            if (stats.noteOns >= minNoteOnsForDetection && stats.pitchBends == 0
                && stats.drumRangeNotes * 2 >= stats.noteOns)
                isPercussionChannel[channel] = true;
        }
    }

    // Yamaha style parts are written with velocity headroom for the arranger's
    // part volume (plus a CC7 channel volume on top), so their hits land well
    // below the scale of the built-in beats. Rescale the percussion velocities
    // so their average matches the built-in beats (~0.72), capped at 2x so a
    // quiet file is not boosted into distortion.
    float sumPercVelocity { 0.0f };
    unsigned percNoteCount { 0 };
    for (unsigned channel = 0; channel < channelStats.size(); ++channel) {
        if (isPercussionChannel[channel]) {
            sumPercVelocity += channelStats[channel].sumVelocity;
            percNoteCount += channelStats[channel].noteOns;
        }
    }
    const float avgPercVelocity = percNoteCount > 0 ? sumPercVelocity / percNoteCount : 1.0f;
    const float velocityGain = std::min(2.0f, std::max(1.0f, 0.72f / std::max(avgPercVelocity, 1e-6f)));

    std::vector<StySection> sections;
    StySection current; // kind None until the first recognized section marker
    double secondsPerQuarter { defaultSecondsPerQuarter };
    double previousTime { 0.0 };
    double timeInQuarters { 0.0 };

    for (const auto& [time, evt] : events) {
        // event.time is absolute seconds; convert the delta with the tempo in
        // effect so that positions stay in quarters even across tempo changes
        timeInQuarters += (time - previousTime) / secondsPerQuarter;
        previousTime = time;

        if (evt->type == fmidi_event_meta) {
            if (auto spq = getSecondsPerQuarter(*evt)) {
                secondsPerQuarter = *spq;
            } else if (evt->data[0] == 0x06 && evt->datalen > 1) {
                // Marker: closes the current section and starts a new one
                // when recognized (SFF/SInt and friends just close it)
                if (current.kind != StySectionKind::None)
                    sections.push_back(std::move(current));

                current = classifyMarker(std::string(reinterpret_cast<const char*>(&evt->data[1]), evt->datalen - 1));
                current.startQuarter = timeInQuarters;
            }
            continue;
        }

        if (evt->type != fmidi_event_message)
            continue;

        if (current.kind == StySectionKind::None)
            continue;

        if (!isPercussionChannel[midi::channel(evt->data[0])])
            continue;

        // Rhythm channels use the Yamaha XG note layout; fold the notes into
        // the GM percussion range for playback
        const uint8_t noteNumber = remapPercussionNote(evt->data[1]);

        switch (midi::status(evt->data[0])) {
        case midi::noteOff:
            closeNote(current.notes, noteNumber, timeInQuarters);
            break;
        case midi::noteOn: {
            // It's a note-off
            if (evt->data[2] == 0) {
                closeNote(current.notes, noteNumber, timeInQuarters);
                break;
            }

            // It's a real note-on
            const float velocity = std::min(1.0f, (evt->data[2] / 127.0f) * velocityGain);
            current.notes.push_back({ timeInQuarters, 0.0, noteNumber, velocity });
            break;
        }
        default:
            break;
        }
    }

    if (current.kind != StySectionKind::None)
        sections.push_back(std::move(current));

    if (sections.empty()) {
        error = BeatDescriptionError::InvalidStyleFile;
        return {};
    }

    const auto timestampComparator = [](const Note& lhs, const Note& rhs) {
        return lhs.timestamp < rhs.timestamp;
    };

    auto finalize = [&timestampComparator](StySection& section) {
        for (auto& note : section.notes) {
            note.timestamp -= section.startQuarter;
            // Notes never closed by a note-off (e.g. cut at a section
            // boundary) would stay zero-length; give them the same minimum
            // gate as closed hits
            note.duration = std::max(note.duration, 0.05);
        }

        std::sort(section.notes.begin(), section.notes.end(), timestampComparator);
    };

    auto beat = std::unique_ptr<BeatDescription>(new BeatDescription());
    beat->name = styleName.empty() ? file.stem().string() : styleName;
    beat->group = "Yamaha";
    beat->bpm = static_cast<float>(60.0 / mainSecondsPerQuarter);
    beat->quartersPerBar = static_cast<double>(quarterPerBars);
    beat->signature = { signatureNum, signatureDenom };

    for (auto& section : sections) {
        finalize(section);

        switch (section.kind) {
        case StySectionKind::Intro:
            if (!beat->intro && !section.notes.empty())
                beat->intro = std::move(section.notes);

            break;
        case StySectionKind::Ending:
            if (!beat->ending && !section.notes.empty())
                beat->ending = std::move(section.notes);

            break;
        case StySectionKind::Main:
            if (section.notes.empty())
                break;

            {
                Part part;
                part.name = section.name;
                part.mainLoop = std::move(section.notes);
                beat->parts.push_back(std::move(part));
            }
            break;
        case StySectionKind::Fill:
            if (section.notes.empty() || beat->parts.empty())
                break;

            {
                // A "Fill In XY" plays when going from section X to section Y;
                // attach it to the part it is played from.
                auto it = std::find_if(beat->parts.begin(), beat->parts.end(),
                    [&section](const Part& part) {
                        return trailingLetter(part.name) == section.fillFrom;
                    });
                if (it == beat->parts.end())
                    it = beat->parts.begin();

                it->fills.push_back(std::move(section.notes));
            }
            break;
        case StySectionKind::None:
            break;
        }
    }

    if (beat->parts.empty()) {
        error = BeatDescriptionError::NoParts;
        return {};
    }

    return beat;
}

}
