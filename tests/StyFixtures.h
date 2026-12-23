#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace batteur_test {

std::vector<uint8_t> styleFixtureBytes(const std::string& filename);
std::filesystem::path styleFixturePath(const std::string& filename);

}
