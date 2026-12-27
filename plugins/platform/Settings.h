#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace batteur::platform {

bool writeFileAtomically(const std::filesystem::path& target, std::string_view content);

class Settings {
public:
    explicit Settings(std::string path = {});

    void load();
    bool save() const;

    std::string loadString(const std::string& key, const std::string& fallback = {}) const;
    void setString(const std::string& key, const std::string& value);

    int loadInt(const std::string& key, int fallback = 0) const;
    void setInt(const std::string& key, int value);

    double loadDouble(const std::string& key, double fallback = 0.0) const;
    void setDouble(const std::string& key, double value);

    nlohmann::json loadJson(const std::string& key, const nlohmann::json& fallback = nlohmann::json::object()) const;
    void setJson(const std::string& key, const nlohmann::json& value);

    const std::string& path() const noexcept { return path_; }

private:
    std::string path_;
    nlohmann::json data_ = nlohmann::json::object();
};

int defaultUiZoom();
void setDefaultUiZoom(int percent);

} // namespace batteur::platform
