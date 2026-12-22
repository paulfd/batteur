#pragma once
#include <nlohmann/json.hpp>
#include <tl/expected.hpp>
#include <optional>
#include "BeatDescription.h"
#include "fmidi/fmidi.h"

enum class ReadingError {
    NotPresent,
    NoFilename,
    MidiFileError,
    WrongIgnoreBars,
    WrongBars,
    ZeroBars,
    WrongNoteListFormat,
    WrongTimeFormat,
    WrongNoteDuration,
    WrongNoteNumber,
    WrongNoteValue,
    NoDataRead
};

enum class BPMError {
    NotPresent,
    NotANumber,
    Negative
};

enum class QuartersPerBarError {
    NotPresent,
    NotANumber,
    Negative,
    Zero
};

// Helper functions

tl::expected<batteur::Sequence, ReadingError> readSequenceByName(const nlohmann::json& json, const fs::path& rootDirectory, const std::string& name = "");
tl::expected<batteur::Sequence, ReadingError> readSequence(const nlohmann::json& json, const fs::path& rootDirectory);
tl::expected<batteur::Accent, ReadingError> readAccent(const nlohmann::json& json);
tl::expected<double, BPMError> checkBPM(const nlohmann::json& bpm);
tl::expected<double, QuartersPerBarError> checkQuartersPerBar(const nlohmann::json& qpb);

std::optional<double> getQuarterPerBars(const fmidi_event_t& evt);
std::optional<double> getSecondsPerQuarter(const fmidi_event_t& evt);