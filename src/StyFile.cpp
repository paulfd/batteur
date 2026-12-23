#include "StyFile.h"
#include "FileReadingHelpers.h"
#include "MidiHelpers.h"
#include "YamahaKits.h"
#include <fmidi/fmidi.h>
#include <algorithm>
#include <array>
#include <bitset>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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
// volumes; never lower them, never clip the loudest note, and at most double
// them.
constexpr float targetAverageVelocity { 0.72f };
constexpr float maximumVelocityGain { 2.0f };

// Channel volume (CC 7) of a part that does not set it, as in GM and XG
constexpr float defaultVolume { 100.0f / 127.0f };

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
    bool isBreak { false };
    double start { 0.0 }; // quarters
    double end { 0.0 }; // quarters
    batteur::Sequence notes;
};

bool isAsciiSpace(char c)
{
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

std::string trim(std::string_view text)
{
    size_t first { 0 };
    while (first < text.size() && isAsciiSpace(text[first]))
        ++first;

    if (first == text.size())
        return {};

    size_t last { text.size() };
    while (last > first && isAsciiSpace(text[last - 1]))
        --last;

    return std::string(text.substr(first, last - first));
}

std::string lowercased(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string metaText(const fmidi_event_t& evt)
{
    if (evt.datalen <= 1)
        return {};

    return trim(std::string_view(reinterpret_cast<const char*>(&evt.data[1]), evt.datalen - 1));
}

bool isVariationLetter(char c)
{
    return c >= 'a' && c <= 'd';
}

std::string_view nextToken(std::string_view text, size_t& pos)
{
    while (pos < text.size() && isAsciiSpace(text[pos]))
        ++pos;

    const size_t start = pos;
    while (pos < text.size() && !isAsciiSpace(text[pos]))
        ++pos;

    return text.substr(start, pos - start);
}

bool matchesPrefix(std::string_view lower, std::string_view prefix)
{
    if (lower.size() < prefix.size() || lower.compare(0, prefix.size(), prefix) != 0)
        return false;

    return lower.size() == prefix.size() || isAsciiSpace(lower[prefix.size()]);
}

// Sections are named "Intro A".."Intro C", "Main A".."Main D",
// "Ending A".."Ending C", "Break", and "Fill In XY", a fill played from main X
// that leads to main Y ("Fill In AA", "Fill In BA"...). Other markers ("SFF2",
// "SInt", "Main Theme"...) are not style sections.
Section classifyMarker(const std::string& text)
{
    Section section;
    section.name = text;
    const auto lower = lowercased(text);
    const std::string_view view { lower };

    if (matchesPrefix(view, "break")) {
        size_t pos { 5 };
        const auto token = nextToken(view, pos);
        const bool validToken = token.empty()
            || (token.size() == 1 && isVariationLetter(token[0]))
            || (token.size() == 2 && isVariationLetter(token[0]) && isVariationLetter(token[1]));
        if (validToken) {
            section.kind = SectionKind::Fill;
            section.isBreak = true;
        }

        return section;
    }

    if (matchesPrefix(view, "intro") || matchesPrefix(view, "ending")) {
        const bool isIntro = view[0] == 'i';
        size_t pos = isIntro ? 5 : 6;
        const auto token = nextToken(view, pos);
        if (token.empty()) {
            section.kind = isIntro ? SectionKind::Intro : SectionKind::Ending;
        } else if (token.size() == 1 && isVariationLetter(token[0])) {
            section.kind = isIntro ? SectionKind::Intro : SectionKind::Ending;
            section.letter = static_cast<char>(std::toupper(static_cast<unsigned char>(token[0])));
        }

        return section;
    }

    if (matchesPrefix(view, "main")) {
        size_t pos { 4 };
        const auto token = nextToken(view, pos);
        if (token.size() == 1 && isVariationLetter(token[0])) {
            section.kind = SectionKind::Main;
            section.letter = static_cast<char>(std::toupper(static_cast<unsigned char>(token[0])));
        }

        return section;
    }

    if (matchesPrefix(view, "fill in")) {
        size_t pos { 7 };
        const auto first = nextToken(view, pos);
        if (first == "break") {
            section.kind = SectionKind::Fill;
            section.isBreak = true;
        } else if (first.size() == 2 && isVariationLetter(first[0]) && isVariationLetter(first[1])) {
            section.kind = SectionKind::Fill;
            section.letter = static_cast<char>(std::toupper(static_cast<unsigned char>(first[0])));
            section.target = static_cast<char>(std::toupper(static_cast<unsigned char>(first[1])));
        } else if (first.size() == 1 && isVariationLetter(first[0])) {
            section.kind = SectionKind::Fill;
            section.letter = static_cast<char>(std::toupper(static_cast<unsigned char>(first[0])));
            const auto second = nextToken(view, pos);
            if (second.size() == 1 && isVariationLetter(second[0]))
                section.target = static_cast<char>(std::toupper(static_cast<unsigned char>(second[0])));
        }

        return section;
    }

    return section;
}

struct TickedEvent {
    uint64_t tick;
    uint8_t rank;
    const fmidi_event_t* event;
};

// Order same-tick events so that note-offs finish the previous section before
// a section marker switches sections, meta events run before control changes,
// and note-ons start after control changes.
uint8_t eventRank(const fmidi_event_t& evt)
{
    if (evt.type == fmidi_event_meta)
        return 1;

    if (evt.type == fmidi_event_message && evt.datalen >= 3) {
        const uint8_t status = midi::status(evt.data[0]);
        if (status == midi::noteOff || (status == midi::noteOn && evt.data[2] == 0))
            return 0;

        if (status == midi::noteOn)
            return 3;
    }

    return 2;
}

std::vector<TickedEvent> eventsInTickOrder(const fmidi_smf_t& smf)
{
    std::vector<TickedEvent> events;
    for (uint16_t track = 0; track < fmidi_smf_get_info(&smf)->track_count; ++track) {
        fmidi_track_iter_t it;
        fmidi_smf_track_begin(&it, track);
        uint64_t tick { 0 };
        while (const fmidi_event_t* evt = fmidi_smf_track_next(&smf, &it)) {
            tick += evt->delta;
            events.push_back({ tick, eventRank(*evt), evt });
        }
    }

    std::stable_sort(events.begin(), events.end(),
        [](const TickedEvent& lhs, const TickedEvent& rhs) {
            if (lhs.tick != rhs.tick)
                return lhs.tick < rhs.tick;

            return lhs.rank < rhs.rank;
        });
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

        f(std::string_view(reinterpret_cast<const char*>(pos), 4), contents, contents + length);
        pos = contents + length;
    }
}

// Returns the byte length of the leading SMF chunks (MThd + MTrk...) so that
// fmidi never treats trailing CASM/OTSc chunks as part of the MIDI stream.
size_t midiDataSize(const std::vector<uint8_t>& data)
{
    const uint8_t* pos = data.data();
    const uint8_t* const end = pos + data.size();
    const uint8_t* midiEnd = pos;
    bool sawTrack { false };

    while (end - pos >= 8) {
        const std::string_view id(reinterpret_cast<const char*>(pos), 4);
        const uint8_t* contents = pos + 8;
        const uint32_t length = readU32be(pos + 4);
        if (length > static_cast<size_t>(end - contents))
            break;

        if (id == "MThd" || id == "MTrk") {
            if (id == "MTrk")
                sawTrack = true;

            midiEnd = contents + length;
            pos = midiEnd;
        } else {
            break;
        }
    }

    return sawTrack ? static_cast<size_t>(midiEnd - data.data()) : data.size();
}

std::vector<std::string> parseSectionList(const uint8_t* begin, const uint8_t* end)
{
    std::vector<std::string> names;
    const std::string_view text(reinterpret_cast<const char*>(begin), static_cast<size_t>(end - begin));
    size_t pos { 0 };
    while (pos < text.size()) {
        const size_t comma = text.find(',', pos);
        const size_t next = (comma == std::string_view::npos) ? text.size() : comma;
        const auto name = lowercased(trim(text.substr(pos, next - pos)));
        if (!name.empty())
            names.push_back(name);

        if (comma == std::string_view::npos)
            break;

        pos = comma + 1;
    }

    return names;
}

std::bitset<16> defaultRhythmChannels()
{
    std::bitset<16> channels;
    channels.set(rhythm1Channel);
    channels.set(rhythm2Channel);
    return channels;
}

// The CASM chunk that follows the MIDI data routes each source channel to an
// arranger part per section group (CSEG). Each CSEG holds an optional Sdec
// chunk naming comma-separated sections, and Ctab (SFF1) or Ctb2 (SFF2)
// entries starting with the source channel, an 8 character name and the
// destination channel.
struct CasmRouting {
    bool present { false };
    bool hasDefaultCseg { false };
    std::bitset<16> defaultRhythm;
    std::map<std::string, std::bitset<16>> sectionRhythm;

    std::bitset<16> rhythmFor(const std::string& sectionName) const
    {
        if (!present)
            return defaultRhythmChannels();

        const auto it = sectionRhythm.find(lowercased(trim(sectionName)));
        if (it != sectionRhythm.end())
            return it->second;

        if (hasDefaultCseg)
            return defaultRhythm;

        return defaultRhythmChannels();
    }
};

CasmRouting parseCasmRouting(const std::vector<uint8_t>& data)
{
    CasmRouting routing;
    forEachChunk(data.data(), data.data() + data.size(), [&](std::string_view id, const uint8_t* begin, const uint8_t* end) {
        if (id != "CASM")
            return;

        forEachChunk(begin, end, [&](std::string_view id, const uint8_t* begin, const uint8_t* end) {
            if (id != "CSEG")
                return;

            std::vector<std::string> csegSections;
            std::bitset<16> csegRhythm;
            bool csegHasEntries { false };

            forEachChunk(begin, end, [&](std::string_view id, const uint8_t* begin, const uint8_t* end) {
                if (id == "Sdec") {
                    auto parsed = parseSectionList(begin, end);
                    csegSections.insert(csegSections.end(), parsed.begin(), parsed.end());
                    return;
                }

                if ((id != "Ctab" && id != "Ctb2") || end - begin < 10)
                    return;

                csegHasEntries = true;
                const uint8_t destination = begin[9];
                if (destination == rhythm1Channel || destination == rhythm2Channel)
                    csegRhythm.set(midi::channel(begin[0]));
            });

            if (!csegHasEntries)
                return;

            routing.present = true;
            if (csegSections.empty()) {
                routing.hasDefaultCseg = true;
                routing.defaultRhythm |= csegRhythm;
            } else {
                for (const auto& name : csegSections)
                    routing.sectionRhythm[name] |= csegRhythm;
            }
        });
    });

    return routing;
}

template <class F>
void forEachSequence(batteur::BeatDescription& beat, F&& f)
{
    if (beat.intro)
        f(*beat.intro);

    if (beat.ending)
        f(*beat.ending);

    if (beat.breakFill)
        f(*beat.breakFill);

    for (auto& part : beat.parts) {
        f(part.mainLoop);
        for (auto& fill : part.fills)
            f(fill);

        if (part.transition)
            f(*part.transition);
    }
}

// Layered drums, from the two rhythm channels or from sounds folded onto the
// same number, play as a single hit: keep the loudest. The tolerance is below
// the spacing of flams, which are left as they are.
void mergeSimultaneousHits(batteur::Sequence& sequence)
{
    constexpr double tolerance { 0.015 };
    std::array<int, 128> lastHit;
    lastHit.fill(-1);
    size_t kept { 0 };
    for (size_t i = 0; i < sequence.size(); ++i) {
        const batteur::Note note = sequence[i];
        int& last = lastHit[note.number];
        if (last >= 0 && note.timestamp - sequence[static_cast<size_t>(last)].timestamp <= tolerance) {
            auto& hit = sequence[static_cast<size_t>(last)];
            const double end = std::max(hit.timestamp + hit.duration, note.timestamp + note.duration);
            hit.duration = end - hit.timestamp;
            hit.velocity = std::max(hit.velocity, note.velocity);
            continue;
        }

        last = static_cast<int>(kept);
        sequence[kept++] = note;
    }

    sequence.erase(sequence.begin() + static_cast<std::ptrdiff_t>(kept), sequence.end());
}

// Lengthen notes that are too short, up to the next hit of the same drum: the
// note-off of a grace note must not cut the hit it leads to.
void enforceMinimumDurations(batteur::Sequence& sequence)
{
    std::array<double, 128> nextHit;
    nextHit.fill(std::numeric_limits<double>::infinity());
    for (auto it = sequence.rbegin(); it != sequence.rend(); ++it) {
        const double gap = nextHit[it->number] - it->timestamp;
        it->duration = std::max(it->duration, std::min(minimumDuration, gap));
        nextHit[it->number] = it->timestamp;
    }
}

char variationSortKey(char letter)
{
    return letter ? letter : 'Z';
}

} // anonymous namespace

namespace batteur {

bool isStyleFile(const std::vector<uint8_t>& data)
{
    return data.size() >= 4 && std::memcmp(data.data(), "MThd", 4) == 0;
}

std::unique_ptr<BeatDescription> buildFromStyleData(const fs::path& file, const std::vector<uint8_t>& data, std::error_code& error)
{
    const size_t midiLength = midiDataSize(data);
    fmidi_smf_u midiFile { fmidi_smf_mem_read(data.data(), midiLength) };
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

    const auto casm = parseCasmRouting(data);
    bool hasName { false };
    bool hasTempo { false };
    bool hasSignature { false };
    std::vector<Section> sections;
    Section current; // kind None until the first section marker
    std::bitset<16> currentRhythmChannels;
    std::array<float, 16> headerVolume;
    headerVolume.fill(defaultVolume);
    std::array<float, 16> headerExpression;
    headerExpression.fill(1.0f);
    std::array<float, 16> sectionVolume = headerVolume;
    std::array<float, 16> sectionExpression = headerExpression;
    // Bank selects take effect on the following program change
    std::array<std::optional<uint8_t>, 16> bankMsb;
    std::array<YamahaKit, 16> headerKit;
    headerKit.fill(YamahaKit::Drums);
    std::array<YamahaKit, 16> sectionKit = headerKit;
    std::array<std::array<int, 128>, 16> openNotes;
    for (auto& channelNotes : openNotes)
        channelNotes.fill(-1);

    auto closeOpenNotes = [&](double endSectionTime) {
        for (auto& channelNotes : openNotes) {
            for (int& index : channelNotes) {
                if (index >= 0) {
                    auto& note = current.notes[static_cast<size_t>(index)];
                    note.duration = std::max(0.0, endSectionTime - note.timestamp);
                    index = -1;
                }
            }
        }
    };

    double time { 0.0 };

    for (const auto& [tick, rank, evt] : eventsInTickOrder(*midiFile)) {
        (void)rank;
        time = static_cast<double>(tick) / ticksPerQuarter;

        if (evt->type == fmidi_event_meta) {
            if (evt->datalen < 1)
                continue;

            if (auto qpb = getQuarterPerBars(*evt)) {
                // Keep the initial style signature; later changes may be pickups or ending bars
                if (!hasSignature) {
                    beat->quartersPerBar = *qpb;
                    beat->signature = { evt->data[1], 1 << evt->data[2] };
                    hasSignature = true;
                }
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
                if (current.kind != SectionKind::None) {
                    closeOpenNotes(time - current.start);
                    sections.push_back(std::move(current));
                }

                current = classifyMarker(metaText(*evt));
                current.start = time;
                currentRhythmChannels = casm.rhythmFor(current.name);
                sectionVolume = headerVolume;
                sectionExpression = headerExpression;
                sectionKit = headerKit;
                for (auto& channelNotes : openNotes)
                    channelNotes.fill(-1);
            }
            continue;
        }

        if (evt->type != fmidi_event_message || evt->datalen < 2)
            continue;

        const uint8_t status = midi::status(evt->data[0]);
        const uint8_t ch = midi::channel(evt->data[0]);

        if (status == midi::programChange) {
            auto& kits = current.kind == SectionKind::None ? headerKit : sectionKit;
            kits[ch] = yamahaKit(ch, bankMsb[ch], evt->data[1]);
            continue;
        }

        if (evt->datalen < 3)
            continue;

        if (status == midi::controlChange) {
            const uint8_t controller = evt->data[1];
            const float value = evt->data[2] / 127.0f;
            if (controller == 0) {
                bankMsb[ch] = evt->data[2];
            } else if (controller == 7) {
                if (current.kind == SectionKind::None)
                    headerVolume[ch] = value;
                else
                    sectionVolume[ch] = value;
            } else if (controller == 11) {
                if (current.kind == SectionKind::None)
                    headerExpression[ch] = value;
                else
                    sectionExpression[ch] = value;
            }
            continue;
        }

        if (status != midi::noteOn && status != midi::noteOff)
            continue;

        if (current.kind == SectionKind::None || !currentRhythmChannels[ch])
            continue;

        const uint8_t rawNote = evt->data[1] & 0x7F;
        const double sectionTime = time - current.start;
        if (status == midi::noteOn && evt->data[2] > 0) {
            if (openNotes[ch][rawNote] >= 0) {
                auto& previous = current.notes[static_cast<size_t>(openNotes[ch][rawNote])];
                previous.duration = std::max(0.0, sectionTime - previous.timestamp);
                openNotes[ch][rawNote] = -1;
            }

            const auto number = toGmPercussion(sectionKit[ch], rawNote);
            if (!number)
                continue;

            const float velocity = (evt->data[2] / 127.0f) * sectionVolume[ch] * sectionExpression[ch];
            if (velocity <= 0.0f)
                continue;

            current.notes.emplace_back(sectionTime, 0.0, *number, velocity);
            openNotes[ch][rawNote] = static_cast<int>(current.notes.size() - 1);
        } else if (openNotes[ch][rawNote] >= 0) {
            auto& note = current.notes[static_cast<size_t>(openNotes[ch][rawNote])];
            note.duration = std::max(0.0, sectionTime - note.timestamp);
            openNotes[ch][rawNote] = -1;
        }
    }

    current.end = time; // the last event ends the last section
    if (current.kind != SectionKind::None) {
        closeOpenNotes(time - current.start);
        sections.push_back(std::move(current));
    }

    bool anyNotes { false };
    for (auto& section : sections) {
        if (section.notes.empty())
            continue;

        anyNotes = true;
        mergeSimultaneousHits(section.notes);
        // Sections span whole bars, possibly ending with silent ones
        constexpr double tolerance { 1e-6 };
        const double rawBars = std::ceil((section.end - section.start) / beat->quartersPerBar - tolerance);
        section.notes.bars = static_cast<unsigned>(std::max(1.0, rawBars));
    }

    if (!anyNotes) {
        error = BeatDescriptionError::InvalidStyleFile;
        return {};
    }

    // Prefer Intro A / Ending A by variation letter, falling back by file order
    size_t bestIntro { sections.size() };
    size_t bestEnding { sections.size() };
    std::vector<size_t> mainIndices;

    for (size_t i = 0; i < sections.size(); ++i) {
        const auto& section = sections[i];
        if (section.notes.empty())
            continue;

        switch (section.kind) {
        case SectionKind::Intro:
            if (bestIntro == sections.size()
                || variationSortKey(section.letter) < variationSortKey(sections[bestIntro].letter))
                bestIntro = i;

            break;
        case SectionKind::Ending:
            if (bestEnding == sections.size()
                || variationSortKey(section.letter) < variationSortKey(sections[bestEnding].letter))
                bestEnding = i;

            break;
        case SectionKind::Main:
            mainIndices.push_back(i);
            break;
        case SectionKind::Fill:
        case SectionKind::None:
            break;
        }
    }

    if (bestIntro < sections.size())
        beat->intro = std::move(sections[bestIntro].notes);

    if (bestEnding < sections.size())
        beat->ending = std::move(sections[bestEnding].notes);

    std::stable_sort(mainIndices.begin(), mainIndices.end(),
        [&](size_t lhs, size_t rhs) {
            return variationSortKey(sections[lhs].letter) < variationSortKey(sections[rhs].letter);
        });

    std::vector<char> partLetters;
    std::map<char, size_t> partIndexByLetter;
    for (size_t i : mainIndices) {
        const size_t partIndex = beat->parts.size();
        partLetters.push_back(sections[i].letter);
        partIndexByLetter.emplace(sections[i].letter, partIndex);
        beat->parts.push_back({ sections[i].name, std::move(sections[i].notes), {}, {}, {} });
    }

    if (beat->parts.empty()) {
        error = BeatDescriptionError::NoParts;
        return {};
    }

    // Attach fills and transitions now that the parts are ordered.
    // A "Fill In XY" leading to the next part becomes that part's transition;
    // in 3/4-part styles "Fill In BA" is Yamaha's universal Break section, like
    // explicit Break markers.
    const auto setBreak = [&](Section& section) {
        if (!beat->breakFill)
            beat->breakFill = std::move(section.notes);
    };
    std::vector<std::optional<Sequence>> ownFills(beat->parts.size());
    for (auto& section : sections) {
        if (section.kind != SectionKind::Fill || section.notes.empty())
            continue;

        if (section.isBreak) {
            setBreak(section);
            continue;
        }

        const auto partIt = partIndexByLetter.find(section.letter);
        if (section.target != 0 && section.target != section.letter) {
            if (partIt != partIndexByLetter.end()) {
                const size_t idx = partIt->second;
                const char nextLetter = partLetters[(idx + 1) % partLetters.size()];
                if (nextLetter == section.target) {
                    if (!beat->parts[idx].transition)
                        beat->parts[idx].transition = std::move(section.notes);
                } else if (section.letter == 'B' && section.target == 'A') {
                    setBreak(section);
                } else {
                    beat->parts[idx].fills.push_back(std::move(section.notes));
                }
            } else if (section.letter == 'B' && section.target == 'A') {
                setBreak(section);
            }
            continue;
        }

        if (partIt != partIndexByLetter.end()) {
            if (!ownFills[partIt->second])
                ownFills[partIt->second] = section.notes;

            beat->parts[partIt->second].fills.push_back(std::move(section.notes));
        }
    }

    // Most styles only have a fill per part ("Fill In AA".."Fill In DD"), which
    // arrangers play when switching to that part: use it as the transition from
    // the previous one, or else the fill of the part being left.
    for (size_t i = 0; beat->parts.size() > 1 && i < beat->parts.size(); ++i) {
        auto& transition = beat->parts[i].transition;
        if (!transition)
            transition = ownFills[(i + 1) % ownFills.size()];

        if (!transition)
            transition = ownFills[i];
    }

    // Asking for a fill always plays one
    if (beat->breakFill) {
        for (auto& part : beat->parts) {
            if (part.fills.empty())
                part.fills.push_back(*beat->breakFill);
        }
    }

    // Normalize loudness over kept sequences only, without clipping peaks
    float velocitySum { 0.0f };
    float maxVelocity { 0.0f };
    size_t noteCount { 0 };
    forEachSequence(*beat, [&](Sequence& sequence) {
        for (const auto& note : sequence) {
            velocitySum += note.velocity;
            maxVelocity = std::max(maxVelocity, note.velocity);
            ++noteCount;
        }
    });

    float velocityGain { 1.0f };
    if (noteCount > 0 && velocitySum > 0.0f && maxVelocity > 0.0f) {
        const float maxGain = std::max(1.0f, std::min(maximumVelocityGain, 1.0f / maxVelocity));
        velocityGain = std::clamp(targetAverageVelocity * noteCount / velocitySum, 1.0f, maxGain);
    }

    forEachSequence(*beat, [&](Sequence& sequence) {
        for (auto& note : sequence)
            note.velocity = std::min(1.0f, note.velocity * velocityGain);

        enforceMinimumDurations(sequence);
    });

    // Populate each part's accent from the crash/accent cymbals used in the style
    constexpr std::array<uint8_t, 4> accentCymbals { 49, 57, 55, 52 };
    const auto pickAccent = [&](const auto& collectMax) -> std::optional<Accent> {
        for (uint8_t cymbal : accentCymbals) {
            const float peak = collectMax(cymbal);
            if (peak > 0.0f)
                return Accent { cymbal, peak };
        }

        return std::nullopt;
    };
    const auto scanSequence = [](const Sequence& sequence, uint8_t cymbal, float& peak) {
        for (const auto& note : sequence) {
            if (note.number == cymbal && note.velocity > peak)
                peak = note.velocity;
        }
    };
    for (auto& part : beat->parts) {
        part.accent = pickAccent([&](uint8_t cymbal) {
            float peak { 0.0f };
            for (const auto& fill : part.fills)
                scanSequence(fill, cymbal, peak);

            if (part.transition)
                scanSequence(*part.transition, cymbal, peak);

            scanSequence(part.mainLoop, cymbal, peak);
            return peak;
        });

        if (!part.accent) {
            part.accent = pickAccent([&](uint8_t cymbal) {
                float peak { 0.0f };
                if (beat->breakFill)
                    scanSequence(*beat->breakFill, cymbal, peak);

                if (beat->ending)
                    scanSequence(*beat->ending, cymbal, peak);

                return peak;
            });
        }
    }

    return beat;
}

}
