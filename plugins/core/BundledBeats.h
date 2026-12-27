#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace batteur::plugin {

struct BundledBeat {
    const char* id;
    const char* name;
    const char* group;
    const char* family;
    float bpm;
    int timeNum;
    int timeDenom;
    const char* author;
    const char* license;
    const char* source;
    const char* comment;
    const char* json;
    size_t jsonSize;
};

const std::vector<BundledBeat>& bundledBeats();
const BundledBeat* findBundledBeat(std::string_view id);

} // namespace batteur::plugin
