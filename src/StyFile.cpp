#include "BeatDescription.h"
#include "FileReadingHelpers.h"
#include "MathHelpers.h"
#include "MidiHelpers.h"
#include <fmidi/fmidi.h>
#include <algorithm>
#include <cctype>
#include <cstring>

namespace {

constexpr uint8_t drumChannel { 9 }; // MIDI channel 10, zero-based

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
            it->duration = max(0.0, time - it->timestamp);
            return;
        }
    }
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

    std::vector<StySection> sections;
    StySection current; // kind None until the first recognized section marker
    std::string styleName;
    unsigned quarterPerBars { 4 };
    int signatureNum { 4 };
    int signatureDenom { 4 };
    double secondsPerQuarter { 0.5 };

    fmidi_seq_u midiSequencer { fmidi_seq_new(midiFile.get()) };
    fmidi_seq_event_t event;
    while (fmidi_seq_next_event(midiSequencer.get(), &event)) {
        const auto& evt = event.event;
        const double timeInQuarters = event.time / secondsPerQuarter;

        if (evt->type == fmidi_event_meta) {
            if (auto qpb = getQuarterPerBars(*evt)) {
                quarterPerBars = static_cast<unsigned>(*qpb);
                signatureNum = evt->data[1];
                signatureDenom = 1 << evt->data[2];
            } else if (auto spq = getSecondsPerQuarter(*evt)) {
                secondsPerQuarter = *spq;
            } else if (evt->data[0] == 0x06 && evt->datalen > 1) {
                // Marker: closes the current section and starts a new one
                // when recognized (SFF/SInt and friends just close it)
                if (current.kind != StySectionKind::None)
                    sections.push_back(std::move(current));

                current = classifyMarker(std::string(reinterpret_cast<const char*>(&evt->data[1]), evt->datalen - 1));
                current.startQuarter = timeInQuarters;
                continue;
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

        if (current.kind == StySectionKind::None)
            continue;

        if (midi::channel(evt->data[0]) != drumChannel)
            continue;

        switch (midi::status(evt->data[0])) {
        case midi::noteOff:
            closeNote(current.notes, evt->data[1], timeInQuarters);
            break;
        case midi::noteOn:
            // It's a note-off
            if (evt->data[2] == 0) {
                closeNote(current.notes, evt->data[1], timeInQuarters);
                break;
            }

            // It's a real note-on
            current.notes.push_back({ timeInQuarters, 0.0, evt->data[1], ((float)evt->data[2]) / 127.0f });
            break;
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
        for (auto& note : section.notes)
            note.timestamp -= section.startQuarter;

        std::sort(section.notes.begin(), section.notes.end(), timestampComparator);
    };

    auto beat = std::unique_ptr<BeatDescription>(new BeatDescription());
    beat->name = styleName.empty() ? file.stem().string() : styleName;
    beat->group = "Yamaha";
    beat->bpm = static_cast<float>(60.0 / secondsPerQuarter);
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
