#include <fstream>
#include <iostream>
#include "BeatDescription.h"
#include "BeatJsonPrinter.h"

void usage()
{
    std::cerr << "Usage: " << '\n';
    std::cerr << "\tbatteur-sty2json YAMAHA_STYLE_FILE.sty [OUTPUT.json]" << '\n';
    std::cerr << "Converts a Yamaha .sty style to the batteur beat format." << '\n';
    std::cerr << "The result is written to OUTPUT.json, or to the standard output." << '\n';
}

int main(int argc, char** argv)
{
    if (argc < 2 || argc > 3) {
        usage();
        return -1;
    }

    std::error_code ec;
    auto beat = batteur::BeatDescription::buildFromStyFile(argv[1], ec);
    if (ec) {
        std::cerr << "Error reading the style file " << argv[1] << " (" << ec.message() << ")\n";
        return -1;
    }

    if (beat == nullptr) {
        std::cerr << "Unexpected error\n";
        return -1;
    }

    if (argc == 3) {
        std::ofstream out(argv[2], std::ios::out | std::ios::trunc);
        if (!out) {
            std::cerr << "Cannot open the output file " << argv[2] << '\n';
            return -1;
        }
        batteur::jsonprint::printBeatDescription(out, *beat);
    } else {
        batteur::jsonprint::printBeatDescription(std::cout, *beat);
    }

    return 0;
}
