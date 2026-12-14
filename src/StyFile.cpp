#include "StyFile.h"
#include "FileReadingHelpers.h"
#include "MidiHelpers.h"
#include <fmidi/fmidi.h>
#include <algorithm>
#include <bitset>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <utility>

namespace {

// Style parts are routed to the arranger parts by their destination channel
// (zero-based): 8 and 9 are the two rhythm parts, i.e. MIDI channels 9 and 10.
// Without a CASM chunk the parts are on these channels in the MIDI data.
constexpr uint8_t rhythm1Channel { 8 };
constexpr uint8_t rhythm2Channel { 9 };

// Duration given to notes that are never closed, or closed on their note-on
// tick: a note-off on the note-on tick can mute the hit in some samplers.
constexpr double minimumDuration { 0.05 };

// Rescale velocities so that their average reaches the one of the built-in
// beats, as style parts leave velocity headroom for the arranger's part
// volumes; never lower them, and at most double them.
constexpr float targetAverageVelocity { 0.72f };
constexpr float maximumVelocityGain { 2.0f };

enum class SectionKind {
    None,
    Intro,
    Main,
    Fill,
    Ending
};

struct Section {
    SectionKind kind { SectionKind::None };
    std::string name;
    // A..D: the variation of an intro, main or ending, the part a fill is
    // played from
    char letter { 0 };
    // A..D: the part a fill leads to, when it names one
    char target { 0 };
    double start { 0.0 }; // quarters
    double end { 0.0 }; // quarters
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

std::string metaText(const fmidi_event_t& evt)
{
    return trim(std::string(reinterpret_cast<const char*>(&evt.data[1]), evt.datalen - 1));
}

// Sections are named "Intro A".."Intro C", "Main A".."Main D",
// "Ending A".."Ending C" and "Fill In XY", a fill played from main X that
// leads to main Y ("Fill In AA", "Fill In BA"...). Other markers ("SFF2",
// "SInt"...) are not sections.
Section classifyMarker(const std::string& text)
{
    static const std::pair<const char*, SectionKind> prefixes[] {
        { "intro", SectionKind::Intro },
        { "main", SectionKind::Main },
        { "fill in", SectionKind::Fill },
        { "ending", SectionKind::Ending },
    };

    Section section;
    section.name = text;
    const auto lower = lowercased(text);
    for (const auto& [prefix, kind] : prefixes) {
        const auto length = std::strlen(prefix);
        if (lower.compare(0, length, prefix) != 0)
            continue;

        section.kind = kind;
        const auto letter = lower.find_first_of("abcd", length);
        if (letter == std::string::npos)
            break;

        section.letter = static_cast<char>(std::toupper(lower[letter]));
        const auto target = lower.find_first_of("abcd", letter + 1);
        if (target != std::string::npos)
            section.target = static_cast<char>(std::toupper(lower[target]));

        break;
    }

    return section;
}

// Yamaha styles use the XG drum map, which adds sounds below and above the GM
// percussion range (35..81). Fold the ones with a GM counterpart into that
// range so that GM drum kits play them; the others (scratches, clicks,
// swirls...) are kept as they are.
uint8_t foldIntoGmRange(uint8_t note)
{
    switch (note) {
    case 25: // Brush Tap
    case 27: // Brush Slap
    case 31: // Snare L
    case 34: // Open Rim Shot
        return 38; // Acoustic Snare
    case 32: // Sticks
        return 75; // Claves
    case 33: // Bass Drum L
        return 35; // Acoustic Bass Drum
    case 82: // Shaker
        return 70; // Maracas
    default:
        return note;
    }
}

void closeNote(batteur::Sequence& notes, uint8_t number, double time)
{
    for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
        if (it->number == number) {
            it->duration = time - it->timestamp;
            return;
        }
    }
}

struct TickedEvent {
    uint64_t tick;
    const fmidi_event_t* event;
};

std::vector<TickedEvent> eventsInTickOrder(const fmidi_smf_t& smf)
{
    std::vector<TickedEvent> events;
    for (uint16_t track = 0; track < fmidi_smf_get_info(&smf)->track_count; ++track) {
        fmidi_track_iter_t it;
        fmidi_smf_track_begin(&it, track);
        uint64_t tick { 0 };
        while (const fmidi_event_t* evt = fmidi_smf_track_next(&smf, &it)) {
            tick += evt->delta;
            events.push_back({ tick, evt });
        }
    }

    std::stable_sort(events.begin(), events.end(),
        [](const TickedEvent& lhs, const TickedEvent& rhs) { return lhs.tick < rhs.tick; });
    return events;
}

uint32_t readU32be(const uint8_t* data)
{
    return (uint32_t { data[0] } << 24) | (uint32_t { data[1] } << 16)
        | (uint32_t { data[2] } << 8) | uint32_t { data[3] };
}

// Calls `f(id, begin, end)` for each chunk (4 character id, 32-bit big endian
// length, contents) between `pos` and `end`, stopping at the first one that
// does not fit.
template <class F>
void forEachChunk(const uint8_t* pos, const uint8_t* end, F&& f)
{
    while (end - pos >= 8) {
        const uint8_t* contents = pos + 8;
        const uint32_t length = readU32be(pos + 4);
        if (length > static_cast<size_t>(end - contents))
            return;

        f(std::string(reinterpret_cast<const char*>(pos), 4), contents, contents + length);
        pos = contents + length;
    }
}

// The CASM chunk that follows the MIDI data routes each source channel to an
// arranger part. Its CSEG chunks hold Ctab (SFF1) or Ctb2 (SFF2) entries
// starting with the source channel, an 8 character name and the destination
// channel.
std::bitset<16> rhythmChannels(const std::vector<uint8_t>& data)
{
    std::bitset<16> channels;
    forEachChunk(data.data(), data.data() + data.size(), [&](const std::string& id, const uint8_t* begin, const uint8_t* end) {
        if (id != "CASM")
            return;

        forEachChunk(begin, end, [&](const std::string& id, const uint8_t* begin, const uint8_t* end) {
            if (id != "CSEG")
                return;

            forEachChunk(begin, end, [&](const std::string& id, const uint8_t* begin, const uint8_t* end) {
                if ((id != "Ctab" && id != "Ctb2") || end - begin < 10)
                    return;

                const uint8_t destination = begin[9];
                if (destination == rhythm1Channel || destination == rhythm2Channel)
                    channels.set(midi::channel(begin[0]));
            });
        });
    });

    if (channels.none()) {
        channels.set(rhythm1Channel);
        channels.set(rhythm2Channel);
    }

    return channels;
}

} // anonymous namespace

namespace batteur {

bool isStyleFile(const std::vector<uint8_t>& data)
{
    return data.size() >= 4 && std::memcmp(data.data(), "MThd", 4) == 0;
}

std::unique_ptr<BeatDescription> buildFromStyleData(const fs::path& file, const std::vector<uint8_t>& data, std::error_code& error)
{
    fmidi_smf_u midiFile { fmidi_smf_mem_read(data.data(), data.size()) };
    // Styles count time in ticks per quarter, not in SMPTE frames
    const auto ticksPerQuarter = midiFile ? fmidi_smf_get_info(midiFile.get())->delta_unit : 0;
    if (ticksPerQuarter == 0 || ticksPerQuarter & 0x8000) {
        error = BeatDescriptionError::InvalidStyleFile;
        return {};
    }

    auto beat = std::unique_ptr<BeatDescription>(new BeatDescription());
    beat->name = file.stem().string();
    beat->group = "Yamaha";
    beat->bpm = 120.0f;
    beat->quartersPerBar = 4.0;
    beat->signature = { 4, 4 };

    const auto isRhythmChannel = rhythmChannels(data);
    bool hasName { false };
    bool hasTempo { false };
    std::vector<Section> sections;
    Section current; // kind None until the first section marker
    double time { 0.0 };

    for (const auto& [tick, evt] : eventsInTickOrder(*midiFile)) {
        time = static_cast<double>(tick) / ticksPerQuarter;

        if (evt->type == fmidi_event_meta) {
            if (auto qpb = getQuarterPerBars(*evt)) {
                beat->quartersPerBar = *qpb;
                beat->signature = { evt->data[1], 1 << evt->data[2] };
            } else if (auto spq = getSecondsPerQuarter(*evt)) {
                // Later tempo changes are ritardandos and the like
                if (!hasTempo)
                    beat->bpm = static_cast<float>(60.0 / *spq);

                hasTempo = true;
            } else if (evt->data[0] == 0x03 && !hasName) {
                // Track name: the style name, unless it is a format marker
                const auto name = metaText(*evt);
                const auto lower = lowercased(name);
                if (!name.empty() && lower.compare(0, 3, "sff") != 0 && lower != "sint") {
                    beat->name = name;
                    hasName = true;
                }
            } else if (evt->data[0] == 0x06) {
                // Marker: ends the current section, and starts a new one if
                // it names one
                current.end = time;
                if (current.kind != SectionKind::None)
                    sections.push_back(std::move(current));

                current = classifyMarker(metaText(*evt));
                current.start = time;
            }
            continue;
        }

        if (evt->type != fmidi_event_message || current.kind == SectionKind::None)
            continue;

        if (!isRhythmChannel[midi::channel(evt->data[0])])
            continue;

        const uint8_t status = midi::status(evt->data[0]);
        const uint8_t number = foldIntoGmRange(evt->data[1]);
        const double sectionTime = time - current.start;
        if (status == midi::noteOn && evt->data[2] > 0)
            current.notes.emplace_back(sectionTime, 0.0, number, evt->data[2] / 127.0f);
        else if (status == midi::noteOn || status == midi::noteOff)
            closeNote(current.notes, number, sectionTime);
    }

    current.end = time; // the last event ends the last section
    if (current.kind != SectionKind::None)
        sections.push_back(std::move(current));

    float velocitySum { 0.0f };
    size_t noteCount { 0 };
    for (const auto& section : sections) {
        for (const auto& note : section.notes) {
            velocitySum += note.velocity;
            ++noteCount;
        }
    }

    if (noteCount == 0) {
        error = BeatDescriptionError::InvalidStyleFile;
        return {};
    }

    const float velocityGain = std::clamp(targetAverageVelocity * noteCount / velocitySum, 1.0f, maximumVelocityGain);
    for (auto& section : sections) {
        for (auto& note : section.notes) {
            note.velocity = std::min(1.0f, note.velocity * velocityGain);
            note.duration = std::max(note.duration, minimumDuration);
        }

        // Sections span whole bars, possibly ending with silent ones
        constexpr double tolerance { 1e-6 };
        section.notes.bars = std::ceil((section.end - section.start) / beat->quartersPerBar - tolerance);
    }

    // The first intro and ending are kept, and each main becomes a part
    for (auto& section : sections) {
        if (section.notes.empty())
            continue;

        switch (section.kind) {
        case SectionKind::Intro:
            if (!beat->intro)
                beat->intro = std::move(section.notes);

            break;
        case SectionKind::Ending:
            if (!beat->ending)
                beat->ending = std::move(section.notes);

            break;
        case SectionKind::Main:
            beat->parts.push_back({ section.name, std::move(section.notes), {}, {} });
            break;
        case SectionKind::Fill:
        case SectionKind::None:
            break;
        }
    }

    if (beat->parts.empty()) {
        error = BeatDescriptionError::NoParts;
        return {};
    }

    // Now that the parts are known, a "Fill In XY" goes to the part X it is
    // played from: as a fill when it leads back to X, and as the transition
    // to the next part otherwise. Fills of a part without drums are dropped.
    std::map<char, Part*> partByLetter;
    for (auto& part : beat->parts)
        partByLetter.emplace(classifyMarker(part.name).letter, &part);

    for (auto& section : sections) {
        const auto part = partByLetter.find(section.letter);
        if (section.kind != SectionKind::Fill || section.notes.empty() || part == partByLetter.end())
            continue;

        if (section.target == 0 || section.target == section.letter)
            part->second->fills.push_back(std::move(section.notes));
        else if (!part->second->transition)
            part->second->transition = std::move(section.notes);
    }

    return beat;
}

}
