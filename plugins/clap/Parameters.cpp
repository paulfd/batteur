#include "Parameters.h"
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

    constexpr std::array<ParamSpec, kClapParamCount> kSpecs = { {
        { kParamMainSwitch, "Main Switch", "Performance", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamAccentSwitch, "Accent Switch", "Performance", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamBreakSwitch, "Break Switch", "Performance", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamAccentNote, "Accent Note", "Settings", 0.0, 127.0, static_cast<double>(plugin::kDefaultAccentNote), kSteppedFlags, ParamKind::Note },
        { kParamTempo, "Tempo", "Sync", static_cast<double>(plugin::kMinTempo), static_cast<double>(plugin::kMaxTempo), static_cast<double>(plugin::kDefaultTempo), kContinuousFlags, ParamKind::Tempo },
        { kParamTempoSync, "Tempo Sync", "Sync", 0.0, 1.0, 1.0, kSteppedFlags, ParamKind::Toggle },
        { kParamTransportSync, "Transport Sync", "Sync", 0.0, 1.0, 1.0, kSteppedFlags, ParamKind::Toggle },
        { kParamMidiTriggers, "MIDI Triggers", "MIDI", 0.0, 1.0, 1.0, kSteppedFlags, ParamKind::Toggle },
        { kParamMidiPassthrough, "MIDI Passthrough", "MIDI", 0.0, 1.0, 1.0, kSteppedFlags, ParamKind::Toggle },
        { kParamOutputChannel, "Output Channel", "MIDI", 1.0, 16.0, 1.0, kSteppedFlags, ParamKind::Channel },
        { kParamTriggerStart, "Trigger Start", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamTriggerFill, "Trigger Fill", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamTriggerNextPart, "Trigger Next Part", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamTriggerEnding, "Trigger Ending", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamTriggerStopNow, "Trigger Stop Now", "Triggers", 0.0, 1.0, 0.0, kSteppedFlags, ParamKind::Toggle },
        { kParamBusyness, "Busy", "Feel", -1.0, 1.0, 0.0, kContinuousFlags, ParamKind::Feel },
        { kParamIntensity, "Intensity", "Feel", -1.0, 1.0, 0.0, kContinuousFlags, ParamKind::Feel },
        { kParamTightness, "Tightness", "Feel", -1.0, 1.0, 0.0, kContinuousFlags, ParamKind::Feel },
    } };

    constexpr const char* kAsWritten = "As written";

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

const std::array<ParamSpec, kClapParamCount>& paramSpecs() noexcept
{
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

std::optional<plugin::ParamId> coreParamForId(clap_id id) noexcept
{
    if (id < kParamTriggerStart)
        return static_cast<plugin::ParamId>(id);

    switch (id) {
    case kParamBusyness: return plugin::ParamId::Busyness;
    case kParamIntensity: return plugin::ParamId::Intensity;
    case kParamTightness: return plugin::ParamId::Tightness;
    default: return {};
    }
}

clap_id idForCoreParam(plugin::ParamId param) noexcept
{
    switch (param) {
    case plugin::ParamId::Busyness: return kParamBusyness;
    case plugin::ParamId::Intensity: return kParamIntensity;
    case plugin::ParamId::Tightness: return kParamTightness;
    default: return static_cast<clap_id>(param);
    }
}

bool formatParamValue(const ParamSpec& spec, double value, char* text, uint32_t size) noexcept
{
    if (!text || size == 0)
        return false;

    const double clamped = std::clamp(value, spec.minValue, spec.maxValue);

    switch (spec.kind) {
    case ParamKind::Toggle:
        std::snprintf(text, size, "%s", clamped >= 0.5 ? "On" : "Off");
        return true;
    case ParamKind::Note: {
        const int note = static_cast<int>(std::lround(clamped));
        const int octave = note / 12 - 1;
        std::snprintf(text, size, "%s%d (%d)", kNoteNames[note % 12], octave, note);
        return true;
    }
    case ParamKind::Tempo:
        std::snprintf(text, size, "%.1f BPM", clamped);
        return true;
    case ParamKind::Channel:
        std::snprintf(text, size, "Ch %d", static_cast<int>(std::lround(clamped)));
        return true;
    case ParamKind::Feel: {
        const int percentage = static_cast<int>(std::lround(100.0 * clamped));
        if (percentage == 0)
            std::snprintf(text, size, "%s", kAsWritten);
        else
            std::snprintf(text, size, "%+d%%", percentage);

        return true;
    }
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

    if (spec.kind == ParamKind::Toggle) {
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

    if (spec.kind == ParamKind::Note) {
        int note = 0;
        if (parseNoteName(text, note)) {
            *value = static_cast<double>(note);
            return true;
        }
    }

    if (spec.kind == ParamKind::Channel) {
        if ((text[0] == 'c' || text[0] == 'C') && (text[1] == 'h' || text[1] == 'H')) {
            text += 2;
            while (std::isspace(static_cast<unsigned char>(*text)))
                ++text;
        }
    }

    if (spec.kind == ParamKind::Feel && iequals(text, kAsWritten)) {
        *value = 0.0;
        return true;
    }

    char* end = nullptr;
    const double parsed = std::strtod(text, &end);
    if (end == text || !std::isfinite(parsed))
        return false;

    const double scale = spec.kind == ParamKind::Feel ? 0.01 : 1.0;
    *value = std::clamp(scale * parsed, spec.minValue, spec.maxValue);
    return true;
}

} // namespace batteur::clap
