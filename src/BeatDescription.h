#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include <string>
#include <fstream>
#include <filesystem>
#include <optional>
#include "Debug.h"

namespace fs = std::filesystem;

namespace batteur {

struct Note {
    Note(double timestamp, double duration, uint8_t number, float velocity)
    : timestamp(timestamp), duration(duration), number(number), velocity(velocity) {}
    double timestamp;
    double duration;
    uint8_t number;
    float velocity;
};

/**
 * @brief Notes sorted by timestamp, in quarters. A sequence lasts up to the
 * end of the bar holding its last note, or `bars` bars if that is longer, so
 * that it can end with silent bars.
 */
struct Sequence : std::vector<Note> {
    using std::vector<Note>::vector;
    unsigned bars { 0 };
};

/// For a Sequence or a VariedSequence
template <class T>
double barCount(const T& sequence, double quartersPerBar)
{
    if (sequence.empty())
        return static_cast<double>(sequence.bars);

    // Notes on the very first beat still make up a bar
    return std::max({ 1.0, static_cast<double>(sequence.bars),
        std::ceil(sequence.back().timestamp / quartersPerBar) });
}

void alignSequenceEnd(Sequence& sequence, double numBars, double quartersPerBar);

/// Note played on demand on top of a part, e.g. a crash
struct Accent {
    static constexpr float defaultVelocity { 0.787f };
    uint8_t number;
    float velocity { defaultVelocity };
};

struct Part {
    std::string name;
    Sequence mainLoop;
    std::vector<Sequence> fills;
    std::optional<Sequence> transition;
    std::optional<Accent> accent;
};

struct TimeSignature {
    int num;
    int denom;
};

struct BeatDescription {
    std::string name;
    std::string group;
    // Where the beat comes from and how it can be shared; empty when unknown
    std::string author;
    std::string license;
    std::string source;
    std::string comment;
    float bpm;
    double quartersPerBar;
    TimeSignature signature;
    std::optional<Sequence> intro;
    std::vector<Part> parts;
    std::optional<Sequence> ending;
    // A fill common to all parts, only played on request
    std::optional<Sequence> breakFill;
    static std::unique_ptr<BeatDescription> buildFromFile(const fs::path& file, std::error_code& error);
    static std::unique_ptr<BeatDescription> buildFromString(const fs::path& virtualFile, const std::string& string, std::error_code& error);
};

enum class BeatDescriptionError {
    NonexistentFile = 1,
    NoFilename,
    NoParts,
    InvalidStyleFile
};

std::error_code make_error_code(BeatDescriptionError);

}

template <>
struct std::is_error_code_enum<batteur::BeatDescriptionError> : true_type {};
