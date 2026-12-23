#include <cmath>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <fmt/core.h>
#include <fmt/ostream.h>
#include <nlohmann/json.hpp>
#include "BeatDescription.h"

using batteur::BeatDescription;
using batteur::Part;
using batteur::Sequence;

static void usage()
{
    std::cerr << "Usage: " << '\n';
    std::cerr << "\tbatteur-serialize BEAT_FILE [OUTPUT.json]" << '\n';
    std::cerr << "Writes a beat description (JSON, or a Yamaha style file) as a monolithic JSON" << '\n';
    std::cerr << "beat to OUTPUT.json, or to the standard output." << '\n';
}

/// A JSON string literal; style files may hold names that are not valid UTF-8
static std::string quoted(const std::string& text)
{
    return nlohmann::json(text).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

static void pad(std::ostream& out, int paddingLevel)
{
    for (int i = 0; i < paddingLevel; ++i)
        fmt::print(out, "  ");
}

static void printSequence(std::ostream& out, const Sequence& sequence, int paddingLevel)
{
    if (sequence.empty()) {
        fmt::print(out, "{{ \"notes\": [] }}");
        return;
    }

    size_t timeWidth = 0, durationWidth = 0, numberWidth = 0, velocityWidth = 0;
    for (const auto& note : sequence) {
        timeWidth = std::max(timeWidth, fmt::format("{:.4f}", note.timestamp).size());
        durationWidth = std::max(durationWidth, fmt::format("{:.4f}", note.duration).size());
        numberWidth = std::max(numberWidth, fmt::format("{}", note.number).size());
        velocityWidth = std::max(velocityWidth, fmt::format("{:.3f}", note.velocity).size());
    }

    fmt::print(out, "{{\n");
    if (sequence.bars > 0) {
        pad(out, paddingLevel + 1);
        fmt::print(out, "\"bars\": {},\n", sequence.bars);
    }
    pad(out, paddingLevel + 1);
    fmt::print(out, "\"notes\": [\n");
    pad(out, paddingLevel + 2);

    unsigned i { 0 };
    while (true) {
        const auto& note = sequence[i];
        fmt::print(out,
            "[{:>{}.4f}, {:>{}.4f}, {:>{}}, {:>{}.3f}]",
            note.timestamp, timeWidth,
            note.duration, durationWidth,
            note.number, numberWidth,
            note.velocity, velocityWidth
        );

        if (++i == sequence.size()) {
            fmt::print(out, "\n");
            break;
        } else {
            fmt::print(out, ",\n");
            pad(out, paddingLevel + 2);
        }
    }
    pad(out, paddingLevel + 1);
    fmt::print(out, "]\n");
    pad(out, paddingLevel);
    fmt::print(out, "}}");
}

static void printPart(std::ostream& out, const Part& part, int paddingLevel)
{
    fmt::print(out, "{{\n");
    pad(out, paddingLevel + 1);
    fmt::print(out, "\"name\": {},\n", quoted(part.name));
    pad(out, paddingLevel + 1);
    fmt::print(out, "\"sequence\": ");
    printSequence(out, part.mainLoop, paddingLevel + 1);

    if (!part.fills.empty()) {
        fmt::print(out, ",\n");
        pad(out, paddingLevel + 1);
        fmt::print(out, "\"fills\": [\n");
        pad(out, paddingLevel + 2);

        unsigned i { 0 };
        while (true) {
            const auto& fill = part.fills[i];
            printSequence(out, fill, paddingLevel + 2);
            if (++i == part.fills.size()) {
                fmt::print(out, "\n");
                pad(out, paddingLevel + 1);
                break;
            } else {
                fmt::print(out, ",\n");
                pad(out, paddingLevel + 2);
            }
        }
        fmt::print(out, "]");
    }

    if (part.transition) {
        fmt::print(out, ",\n");
        pad(out, paddingLevel + 1);
        fmt::print(out, "\"transition\": ");
        printSequence(out, *part.transition, paddingLevel + 1);
    }

    if (part.accent) {
        fmt::print(out, ",\n");
        pad(out, paddingLevel + 1);
        fmt::print(out, "\"accent\": {{ \"number\": {}, \"velocity\": {:.3f} }}",
            part.accent->number, part.accent->velocity);
    }

    fmt::print(out, "\n");
    pad(out, paddingLevel);
    fmt::print(out, "}}");
}

static void printBeatDescription(std::ostream& out, const BeatDescription& beat)
{
    fmt::print(out, "{{\n");
    pad(out, 1);
    fmt::print(out, "\"name\": {},\n", quoted(beat.name));
    pad(out, 1);
    const auto printString = [&out](const char* key, const std::string& value) {
        if (value.empty())
            return;

        fmt::print(out, "\"{}\": {},\n", key, quoted(value));
        pad(out, 1);
    };
    printString("group", beat.group);
    printString("author", beat.author);
    printString("license", beat.license);
    printString("source", beat.source);
    printString("comment", beat.comment);
    fmt::print(out, "\"bpm\": {},\n", beat.bpm);
    pad(out, 1);
    // Emit signature when it matches quartersPerBar exactly; otherwise preserve quarters_per_bar
    if (beat.signature.num > 0 && beat.signature.denom > 0
        && std::abs(beat.signature.num * 4.0 / beat.signature.denom - beat.quartersPerBar) < 1e-6) {
        fmt::print(out, "\"signature\": [{}, {}]", beat.signature.num, beat.signature.denom);
    } else {
        fmt::print(out, "\"quarters_per_bar\": {}", beat.quartersPerBar);
    }

    if (beat.intro) {
        fmt::print(out, ",\n");
        pad(out, 1);
        fmt::print(out, "\"intro\": ");
        printSequence(out, *beat.intro, 1);
    }

    if (beat.ending) {
        fmt::print(out, ",\n");
        pad(out, 1);
        fmt::print(out, "\"ending\": ");
        printSequence(out, *beat.ending, 1);
    }

    if (beat.breakFill) {
        fmt::print(out, ",\n");
        pad(out, 1);
        fmt::print(out, "\"break\": ");
        printSequence(out, *beat.breakFill, 1);
    }

    if (!beat.parts.empty()) {
        fmt::print(out, ",\n");
        pad(out, 1);
        fmt::print(out, "\"parts\": [\n");
        pad(out, 2);

        unsigned i { 0 };
        while (true) {
            const auto& part = beat.parts[i];
            printPart(out, part, 2);
            if (++i == beat.parts.size()) {
                fmt::print(out, "\n");
                pad(out, 1);
                break;
            } else {
                fmt::print(out, ",\n");
                pad(out, 2);
            }
        }

        fmt::print(out, "]\n");
        pad(out, 0);
    }

    fmt::print(out, "}}\n");
}

int main(int argc, char** argv)
{
    if (argc < 2 || argc > 3) {
        usage();
        return -1;
    }

    std::error_code ec;
    auto beat = BeatDescription::buildFromFile(argv[1], ec);
    if (ec) {
        std::cerr << "Error reading the file " << argv[1] << " (" << ec.message() << ")\n";
        return -1;
    }

    if (beat == nullptr) {
        std::cerr << "Unexpected error\n";
        return -1;
    }

    if (argc == 2) {
        printBeatDescription(std::cout, *beat);
        return 0;
    }

    std::ofstream out(argv[2], std::ios::out | std::ios::trunc);
    if (!out) {
        std::cerr << "Cannot open the output file " << argv[2] << '\n';
        return -1;
    }

    printBeatDescription(out, *beat);
    out.flush();
    if (!out) {
        std::cerr << "Error writing to the output file " << argv[2] << '\n';
        return -1;
    }

    return 0;
}
