#pragma once
#include "BeatDescription.h"
#include <limits>
#include <optional>
#include <vector>

namespace batteur {

/// What the player can change in a beat, from -1 to 1. At 0, it plays as written.
struct Settings {
    float busyness { 0.0f };
    float intensity { 0.0f };
    float tightness { 0.0f };
    /// How fast it plays, compared to the tempo of the beat
    double speed { 1.0 };
};

/// A note as written, or one that the busyness can add, and how it follows the settings
struct VariedNote : Note {
    /// It plays from this busyness up, and up to this speed
    float busyness { -1.0f };
    double fastestSpeed { std::numeric_limits<double>::infinity() };
    /// How much a hard hitting drummer leans on it, from 0 for a ghost note to 1
    float accent { 0.5f };
    /// How far it goes when the beat is tight, in quarters, and the velocity it gets
    double tightShift { 0.0 };
    float tightVelocity { velocity };
    /// How far it can go when the beat is loose, in quarters, and how much its velocity
    /// can change
    double looseShift { 0.0 };
    float looseVelocity { 0.0f };
    /// No setting brings it before this time, in quarters: the start of its bar, where the
    /// sequences follow each other, or its own time if it is written slightly ahead of it
    double earliest { 0.0 };

    /// No setting brings a note earlier than this, in quarters
    static constexpr double mostEarly { 0.12 };

    bool plays(const Settings& settings) const
    {
        return busyness <= settings.busyness && settings.speed <= fastestSpeed;
    }

    /// The note to play. A loose beat is not the same in each pass of a loop.
    Note variation(const Settings& settings, unsigned pass = 0) const;
};

/// Sorted by timestamp as written, as a Sequence
struct VariedSequence : std::vector<VariedNote> {
    unsigned bars { 0 }; // As written, or 0
    /// How long it lasts, at least one bar, with or without an explicit length
    unsigned totalBars { 1 };

    /// The notes to play, e.g. to show them. This is the written sequence at 0.
    Sequence variation(const Settings& settings, unsigned pass = 0) const;
};

/**
 * @brief A beat that can be played with any settings. All that depends on the beat is
 * computed here, once: the variations are then cheap, and safe on the audio thread for
 * a note.
 */
struct VariedBeat {
    explicit VariedBeat(BeatDescription written);

    struct Part {
        VariedSequence loop;
        std::vector<VariedSequence> fills;
        std::optional<VariedSequence> transition;
    };

    BeatDescription written;
    std::vector<Part> parts;
    std::optional<VariedSequence> intro;
    std::optional<VariedSequence> ending;
    std::optional<VariedSequence> breakFill;
};

}
