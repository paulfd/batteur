#include "BeatDescription.h"
#include "MathHelpers.h"
#include <fmidi/fmidi.h>
#include <tl/expected.hpp>
#include "FileReadingHelpers.h"
#include <nlohmann/json.hpp>
#include "StyFile.h"
#include "Variations.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

using nlohmann::json;

namespace { // anonymous namespace

struct BeatDescriptionErrorCategory : std::error_category {
    const char* name() const noexcept override;
    std::string message(int ev) const override;
};

const char* BeatDescriptionErrorCategory::name() const noexcept
{
    return "beat-descriptions";
}

std::string BeatDescriptionErrorCategory::message(int ev) const
{
    switch (static_cast<batteur::BeatDescriptionError>(ev)) {
    case batteur::BeatDescriptionError::NonexistentFile:
        return "File does not exist";

    case batteur::BeatDescriptionError::NoFilename:
        return "No filename key in the JSON dictionary";

    case batteur::BeatDescriptionError::NoParts:
        return "No parts found in the JSON dictionary";

    case batteur::BeatDescriptionError::InvalidStyleFile:
        return "Not a readable Yamaha style file";

    default:
        return "Unknown error";
    }
}

// https://akrzemi1.wordpress.com/2017/07/12/your-own-error-code/
const BeatDescriptionErrorCategory beatDescriptionErrorCategory {};

}

std::error_code batteur::make_error_code(batteur::BeatDescriptionError e)
{
    return { static_cast<int>(e), beatDescriptionErrorCategory };
}

namespace batteur{
  
double barCount(const Sequence& sequence, double quartersPerBar)
{
    if (sequence.empty())
        return static_cast<double>(sequence.bars);

    // Notes on the very first beat still make up a bar
    return std::max({ 1.0, static_cast<double>(sequence.bars),
        std::ceil(sequence.back().timestamp / quartersPerBar) });
}

void alignSequenceEnd(Sequence& sequence, double numBars, double quartersPerBar)
{
    const double sequenceBars = barCount(sequence, quartersPerBar);
    DBG("Number of bars in the sequence to align" << sequenceBars
        << "vs the one to align to" << numBars);
    const double shift = (numBars - sequenceBars) * quartersPerBar;
    DBG("Shifting by " << shift);

    if (shift < 0.0) {
        sequence.erase(
            sequence.begin(),
            std::find_if(
                sequence.begin(),
                sequence.end(),
                [shift](const Note& note) { return note.timestamp >= -shift; }));
    }

    for (auto& note : sequence)
        note.timestamp += shift;

    if (sequence.bars > 0)
        sequence.bars = static_cast<unsigned>(std::max(0.0, std::ceil(numBars)));
}

std::unique_ptr<BeatDescription> buildDescriptionFromJson(const fs::path& virtualFile, const nlohmann::json& json, std::error_code& error)
{
    auto beat = std::unique_ptr<BeatDescription>(new BeatDescription());

    // Minimal file
    const auto title = json.find("name");
    if (title == json.end() || !title->is_string()) {
        error = BeatDescriptionError::NoFilename;
        return {};
    }
    beat->name = *title;

    const auto readString = [&json](const char* key, std::string& value) {
        const auto entry = json.find(key);
        if (entry != json.end() && entry->is_string())
            value = *entry;
    };
    readString("group", beat->group);
    readString("author", beat->author);
    readString("license", beat->license);
    readString("source", beat->source);
    readString("comment", beat->comment);

    const auto parts = json.find("parts");
    if (parts == json.end() || !parts->is_array() || parts->size() == 0) {
        error = BeatDescriptionError::NoParts;
        return {};
    }

    beat->bpm = 120.0;
    const auto bpm = json.find("bpm");
    if (bpm != json.end())
        beat->bpm = static_cast<float>(checkBPM(*bpm).value_or(beat->bpm));

    beat->quartersPerBar = 4;
    beat->signature = { 4, 4 };
    const auto qpb = json.find("quarters_per_bar");
    const auto sig = json.find("signature");
    if (qpb != json.end()) {
        beat->quartersPerBar = checkQuartersPerBar(*qpb).value_or(beat->quartersPerBar);
        beat->signature.num = static_cast<int>(beat->quartersPerBar);
    } else if (sig != json.end() && sig->is_array() && sig->size() == 2) {
        const auto s = *sig;
        // A signature is one value: don't combine a valid half with a default
        // (or accept zero as a denominator).
        if (s[0].is_number_unsigned() && s[1].is_number_unsigned() &&
            s[0].get<unsigned>() > 0 && s[1].get<unsigned>() > 0) {
            beat->signature.num = s[0].get<int>();
            beat->signature.denom = s[1].get<int>();
            beat->quartersPerBar = beat->signature.num * 4.0 / beat->signature.denom;
        }
    }

    const auto rootDirectory = virtualFile.parent_path();

    if (auto seq = readSequenceByName(json, rootDirectory, "intro"))
        beat->intro = std::move(*seq);

    if (auto seq = readSequenceByName(json, rootDirectory, "ending"))
        beat->ending = std::move(*seq);

    if (auto seq = readSequenceByName(json, rootDirectory, "break"))
        beat->breakFill = std::move(*seq);

    for (auto& part : *parts) {
        if (!part.is_object())
            continue;

        Part newPart;
        const auto partName = part.find("name");
        if (partName != part.end() && partName->is_string())
            newPart.name = *partName;

        auto mainLoop = readSequenceByName(part, rootDirectory, "sequence");
        if (!mainLoop)
            continue;

        newPart.mainLoop = std::move(*mainLoop);

        const auto fills = part.find("fills");
        if (fills != part.end() && fills->is_array()) {
            for (auto& fill : *fills) {
                if (auto seq = readSequence(fill, rootDirectory)) {
                    newPart.fills.push_back(std::move(*seq));
                }
            }
        }

        if (auto seq = readSequenceByName(part, rootDirectory, "transition")) {
            newPart.transition = std::move(*seq);
        }

        const auto accent = part.find("accent");
        if (accent != part.end()) {
            if (auto read = readAccent(*accent))
                newPart.accent = *read;
        }
        beat->parts.push_back(std::move(newPart));
    }

    if (beat->parts.empty()) {
        error = BeatDescriptionError::NoParts;
        return {};
    }

    return beat;
}

static std::unique_ptr<BeatDescription> withVariations(std::unique_ptr<BeatDescription> beat)
{
    if (beat)
        prepareVariations(*beat);

    return beat;
}

std::unique_ptr<BeatDescription> BeatDescription::buildFromFile(const fs::path& file, std::error_code& error)
{
    if (!fs::exists(file) || fs::is_directory(file)) {
        error = BeatDescriptionError::NonexistentFile;
        return {};
    }

    std::ifstream inputStream { file, std::ios::binary };
    if (!inputStream) {
        error = BeatDescriptionError::NonexistentFile;
        return {};
    }

    const std::vector<uint8_t> data { std::istreambuf_iterator<char>(inputStream), {} };
    if (isStyleFile(data))
        return withVariations(buildFromStyleData(file, data, error));

    return withVariations(buildDescriptionFromJson(
        file, nlohmann::json::parse(data.begin(), data.end(), nullptr, false), error));
}

std::unique_ptr<BeatDescription> BeatDescription::buildFromString(const fs::path& virtualFile, const std::string& string, std::error_code& error)
{
    return withVariations(buildDescriptionFromJson(
        virtualFile, nlohmann::json::parse(string, nullptr, false), error));
}
  
}