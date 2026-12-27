// Inline Display (Ardour, Mixbus, Carla): a compact status view in the mixer strip.
#pragma once

#include "Types.h"
#include <ardour/lv2_extensions.h>
#include <cstdint>
#include <string>
#include <vector>

namespace batteur::lv2 {

struct DisplayInfo {
    std::string title;
    std::string detail;
    plugin::Status status = plugin::Status::Stopped;
    bool hasError = false;
    bool hasBeat = false;
    int timeNum = 4;
    float barPosition = 0.0f;
};

/// Renders an ARGB32 surface owned by this object, valid until the next call.
class InlineDisplayRenderer {
public:
    LV2_Inline_Display_Image_Surface* render(const DisplayInfo& info, uint32_t maxWidth, uint32_t maxHeight);

private:
    std::vector<uint32_t> pixels_;
    LV2_Inline_Display_Image_Surface surface_ {};
};

} // namespace batteur::lv2
