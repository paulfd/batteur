#pragma once

#include "Ids.h"
#include "Types.h"
#include <array>
#include <clap/stream.h>
#include <string>

namespace batteur::clap {

struct Session {
    int version = 1;
    plugin::BeatOrigin origin = plugin::BeatOrigin::Bundled;
    std::string beat = plugin::kDefaultBeatId;
    std::array<double, kClapParamCount> params {};
};

bool writeSession(const Session& session, const clap_ostream* stream);
bool readSession(Session& session, const clap_istream* stream);

} // namespace batteur::clap
