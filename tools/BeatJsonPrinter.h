#pragma once
#include <ostream>
#include <fmt/core.h>
#include <fmt/ostream.h>
#include "BeatDescription.h"

namespace batteur {
namespace jsonprint {

inline void pad(std::ostream& out, int paddingLevel)
{
    for (int i = 0; i < paddingLevel; ++i)
        fmt::print(out, "  ");
}

inline void printSequence(std::ostream& out, const Sequence& sequence, int paddingLevel)
{
    if (sequence.empty())
        return;

    fmt::print(out, "{{\n");
    pad(out, paddingLevel + 1);
    fmt::print(out, "\"notes\": [\n");
    pad(out, paddingLevel + 2);

    unsigned i { 0 };
    while (true) {
        const auto& note = sequence[i];
        fmt::print(out,
            "{{ \"time\": {:.4f}, \"duration\": {:.4f}, \"number\": {:3d}, \"velocity\": {:.6f} }}",
            note.timestamp,
            note.duration,
            note.number,
            note.velocity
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

inline void printPart(std::ostream& out, const Part& part, int paddingLevel)
{
    fmt::print(out, "{{\n");
    pad(out, paddingLevel + 1);
    fmt::print(out, "\"name\": \"{}\",\n", part.name);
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

    fmt::print(out, "\n");
    pad(out, paddingLevel);
    fmt::print(out, "}}");
}

inline void printBeatDescription(std::ostream& out, const BeatDescription& beat)
{
    fmt::print(out, "{{\n");
    pad(out, 1);
    fmt::print(out, "\"name\": \"{}\",\n", beat.name);
    pad(out, 1);
    if (beat.group != "") {
        fmt::print(out, "\"group\": \"{}\",\n", beat.group);
        pad(out, 1);
    }
    fmt::print(out, "\"bpm\": {},\n", beat.bpm);
    pad(out, 1);
    fmt::print(out, "\"quarters_per_bar\": {}", beat.quartersPerBar);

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

}
}
