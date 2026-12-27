#include "Session.h"
#include "Parameters.h"
#include <algorithm>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <vector>

namespace batteur::clap {

namespace {

    constexpr size_t kMaxSessionBytes = 1024 * 1024;

    bool writeAll(const clap_ostream* stream, const char* data, size_t size)
    {
        size_t written = 0;
        while (written < size) {
            const int64_t n = stream->write(stream, data + written, static_cast<uint64_t>(size - written));
            if (n <= 0)
                return false;

            written += static_cast<size_t>(n);
        }
        return true;
    }

    bool readAll(const clap_istream* stream, std::string& out)
    {
        out.clear();
        char buffer[4096];
        while (true) {
            const int64_t n = stream->read(stream, buffer, sizeof(buffer));
            if (n < 0)
                return false;

            if (n == 0)
                break;

            if (out.size() + static_cast<size_t>(n) > kMaxSessionBytes)
                return false;

            out.append(buffer, static_cast<size_t>(n));
        }
        return !out.empty();
    }

} // namespace

bool writeSession(const Session& session, const clap_ostream* stream)
{
    if (!stream || !stream->write)
        return false;

    nlohmann::json j;
    j["version"] = session.version;
    switch (session.origin) {
    case plugin::BeatOrigin::Bundled: j["origin"] = "bundled"; break;
    case plugin::BeatOrigin::File: j["origin"] = "file"; break;
    case plugin::BeatOrigin::None: j["origin"] = "none"; break;
    }
    j["beat"] = session.beat;

    nlohmann::json params = nlohmann::json::object();
    size_t count = 0;
    const ParamSpec* specs = paramSpecs(count);
    for (size_t i = 0; i < count; ++i)
        params[std::to_string(specs[i].id)] = session.params[i];

    j["params"] = std::move(params);

    try {
        const std::string text = j.dump();
        return writeAll(stream, text.data(), text.size());
    } catch (...) {
        return false;
    }
}

bool readSession(Session& session, const clap_istream* stream)
{
    if (!stream || !stream->read)
        return false;

    std::string text;
    if (!readAll(stream, text))
        return false;

    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        if (!j.is_object())
            return false;

        session.version = j.value("version", 1);
        const std::string origin = j.value("origin", "bundled");
        if (origin == "file")
            session.origin = plugin::BeatOrigin::File;
        else if (origin == "none")
            session.origin = plugin::BeatOrigin::None;
        else
            session.origin = plugin::BeatOrigin::Bundled;

        session.beat = j.value("beat", std::string());

        size_t count = 0;
        const ParamSpec* specs = paramSpecs(count);
        for (size_t i = 0; i < count; ++i)
            session.params[i] = specs[i].defaultValue;

        if (const auto it = j.find("params"); it != j.end() && it->is_object()) {
            for (size_t i = 0; i < count; ++i) {
                const std::string key = std::to_string(specs[i].id);
                if (const auto pit = it->find(key); pit != it->end() && pit->is_number())
                    session.params[i] = std::clamp(pit->get<double>(), specs[i].minValue, specs[i].maxValue);
            }
        }

        return true;
    } catch (...) {
        return false;
    }
}

} // namespace batteur::clap
