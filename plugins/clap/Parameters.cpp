#include "Parameters.h"
#include "Types.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace batteur::clap {

namespace {

    constexpr uint32_t kSteppedFlags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED;
    constexpr uint32_t kContinuousFlags = CLAP_PARAM_IS_AUTOMATABLE;

    constexpr ParamSpec kSpecs[] = {
        { kParamMainSwitch, "Main Switch", "Performance", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
        { kParamAccentSwitch, "Accent Switch", "Performance", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
        { kParamBreakSwitch, "Break Switch", "Performance", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
        { kParamAccentNote, "Accent Note", "Settings", 0.0, 127.0, static_cast<double>(plugin::kDefaultAccentNote), kSteppedFlags, false, true, false, false },
        { kParamTempo, "Tempo", "Sync", static_cast<double>(plugin::kMinTempo), static_cast<double>(plugin::kMaxTempo), static_cast<double>(plugin::kDefaultTempo), kContinuousFlags, false, false, true, false },
        { kParamTempoSync, "Tempo Sync", "Sync", 0.0, 1.0, 1.0, kSteppedFlags, true, false, false, false },
        { kParamTransportSync, "Transport Sync", "Sync", 0.0, 1.0, 1.0, kSteppedFlags, true, false, false, false },
        { kParamMidiTriggers, "MIDI Triggers", "MIDI", 0.0, 1.0, 1.0, kSteppedFlags, true, false, false, false },
        { kParamMidiPassthrough, "MIDI Passthrough", "MIDI", 0.0, 1.0, 1.0, kSteppedFlags, true, false, false, false },
        { kParamOutputChannel, "Output Channel", "MIDI", 1.0, 16.0, 1.0, kSteppedFlags, false, false, false, true },
        { kParamTriggerStart, "Trigger Start", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
        { kParamTriggerFill, "Trigger Fill", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
        { kParamTriggerNextPart, "Trigger Next Part", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
        { kParamTriggerEnding, "Trigger Ending", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
        { kParamTriggerStopNow, "Trigger Stop Now", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, true, false, false, false },
    };

    constexpr const char* kNoteNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };

    bool iequals(const char* a, const char* b) noexcept
    {
        while (*a && *b) {
            if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
                return false;

            ++a;
            ++b;
        }
        return *a == '\0' && *b == '\0';
    }

    bool parseNoteName(const char* text, int& outNote) noexcept
    {
        if (!text || !*text)
            return false;

        while (std::isspace(static_cast<unsigned char>(*text)))
            ++text;

        const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(*text)));
        int semitone = -1;
        switch (letter) {
        case 'C': semitone = 0; break;
        case 'D': semitone = 2; break;
        case 'E': semitone = 4; break;
        case 'F': semitone = 5; break;
        case 'G': semitone = 7; break;
        case 'A': semitone = 9; break;
        case 'B': semitone = 11; break;
        default: return false;
        }

        ++text;
        if (*text == '#') {
            ++semitone;
            ++text;
        } else if (*text == 'b') {
            --semitone;
            ++text;
        }

        char* end = nullptr;
        const long octave = std::strtol(text, &end, 10);
        if (end == text)
            return false;

        const long midiNote = (octave + 1) * 12 + semitone;
        if (midiNote < 0 || midiNote > 127)
            return false;

        outNote = static_cast<int>(midiNote);
        return true;
    }

} // namespace

const ParamSpec* paramSpecs(size_t& count) noexcept
{
    count = sizeof(kSpecs) / sizeof(kSpecs[0]);
    return kSpecs;
}

const ParamSpec* findParamSpec(clap_id id) noexcept
{
    const int32_t idx = paramIndexForId(id);
    return idx >= 0 ? &kSpecs[static_cast<size_t>(idx)] : nullptr;
}

int32_t paramIndexForId(clap_id id) noexcept
{
    if (id < kClapParamCount)
        return static_cast<int32_t>(id);

    return -1;
}

bool formatParamValue(const ParamSpec& spec, double value, char* text, uint32_t size) noexcept
{
    if (!text || size == 0)
        return false;

    const double clamped = std::clamp(value, spec.minValue, spec.maxValue);

    if (spec.isToggle) {
        std::snprintf(text, size, "%s", clamped >= 0.5 ? "On" : "Off");
        return true;
    }

    if (spec.isNote) {
        const int note = static_cast<int>(std::lround(clamped));
        const int octave = note / 12 - 1;
        std::snprintf(text, size, "%s%d (%d)", kNoteNames[note % 12], octave, note);
        return true;
    }

    if (spec.isTempo) {
        std::snprintf(text, size, "%.1f BPM", clamped);
        return true;
    }

    if (spec.isChannel) {
        std::snprintf(text, size, "Ch %d", static_cast<int>(std::lround(clamped)));
        return true;
    }

    std::snprintf(text, size, "%.2f", clamped);
    return true;
}

bool parseParamText(const ParamSpec& spec, const char* text, double* value) noexcept
{
    if (!text || !value)
        return false;

    while (std::isspace(static_cast<unsigned char>(*text)))
        ++text;

    if (*text == '\0')
        return false;

    if (spec.isToggle) {
        if (iequals(text, "on") || iequals(text, "true") || iequals(text, "yes") || iequals(text, "1")) {
            *value = 1.0;
            return true;
        }
        if (iequals(text, "off") || iequals(text, "false") || iequals(text, "no") || iequals(text, "0")) {
            *value = 0.0;
            return true;
        }
        return false;
    }

    if (spec.isNote) {
        int note = 0;
        if (parseNoteName(text, note)) {
            *value = static_cast<double>(note);
            return true;
        }
    }

    if (spec.isChannel) {
        if ((text[0] == 'c' || text[0] == 'C') && (text[1] == 'h' || text[1] == 'H')) {
            text += 2;
            while (std::isspace(static_cast<unsigned char>(*text)))
                ++text;
        }
    }

    char* end = nullptr;
    const double parsed = std::strtod(text, &end);
    if (end == text || !std::isfinite(parsed))
        return false;

    *value = std::clamp(parsed, spec.minValue, spec.maxValue);
    return true;
}

} // namespace batteur::clap
