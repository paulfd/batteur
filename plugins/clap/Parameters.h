#pragma once

#include "Ids.h"
#include <array>
#include <clap/ext/params.h>
#include <cstdint>

namespace batteur::clap {

enum class ParamKind : uint8_t {
    Toggle,
    Note,
    Tempo,
    Channel
};

struct ParamSpec {
    clap_id id;
    const char* name;
    const char* module;
    double minValue;
    double maxValue;
    double defaultValue;
    uint32_t flags;
    ParamKind kind;
};

const std::array<ParamSpec, kClapParamCount>& paramSpecs() noexcept;
const ParamSpec* findParamSpec(clap_id id) noexcept;
int32_t paramIndexForId(clap_id id) noexcept;
bool formatParamValue(const ParamSpec& spec, double value, char* text, uint32_t size) noexcept;
bool parseParamText(const ParamSpec& spec, const char* text, double* value) noexcept;

} // namespace batteur::clap
