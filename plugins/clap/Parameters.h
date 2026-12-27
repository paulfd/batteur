#pragma once

#include "Ids.h"
#include <clap/ext/params.h>
#include <cstddef>
#include <cstdint>

namespace batteur::clap {

struct ParamSpec {
    clap_id id;
    const char* name;
    const char* module;
    double minValue;
    double maxValue;
    double defaultValue;
    uint32_t flags;
    bool isToggle;
    bool isNote;
    bool isTempo;
    bool isChannel;
};

const ParamSpec* paramSpecs(size_t& count) noexcept;
const ParamSpec* findParamSpec(clap_id id) noexcept;
int32_t paramIndexForId(clap_id id) noexcept;
bool formatParamValue(const ParamSpec& spec, double value, char* text, uint32_t size) noexcept;
bool parseParamText(const ParamSpec& spec, const char* text, double* value) noexcept;

} // namespace batteur::clap
