#pragma once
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
    /// Only played from this busyness up, see Part::variedLoop
    float busyness { -1.0f };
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

double barCount(const Sequence& sequence, double quartersPerBar);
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
    /// The main loop, along with the hits that a higher busyness brings. It is
    /// prepared when the beat loads, and is empty for a beat built by hand.
    Sequence variedLoop {};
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
