#pragma once
#include "Groove.h"
#include <vector>

namespace batteur {

/// The hits of a loop and new ones, each with the busyness from which it plays
std::vector<Hit> arrange(const std::vector<Hit>& loop, const Grid& grid);

/// The hits of a fill, with the busyness from which each plays. No hit is added.
std::vector<Hit> arrangeFill(const std::vector<Hit>& fill, const Grid& grid);

}
