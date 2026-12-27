#include "Settings.h"
#include "Filesystem.h"
#include <algorithm>
#include <fstream>
#include <mutex>
#include <system_error>

namespace batteur::platform {

namespace {
    std::mutex& settingsFileMutex()
    {
        static std::mutex mutex;
        return mutex;
    }
} // namespace

bool writeFileAtomically(const fs::path& target, std::string_view content)
{
    std::error_code ec;
    if (target.has_parent_path())
        fs::create_directories(target.parent_path(), ec);

    fs::path temp = target;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;

        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out)
            return false;
    }

    fs::rename(temp, target, ec);
    if (ec) {
        fs::remove(target, ec);
        ec.clear();
        fs::rename(temp, target, ec);
    }
    return !ec;
}

Settings::Settings(std::string path)
    : path_(path.empty() ? settingsPath() : std::move(path))
{
    load();
}

void Settings::load()
{
    std::lock_guard<std::mutex> lock(settingsFileMutex());
    data_ = nlohmann::json::object();
    std::ifstream in(utf8ToPath(path_), std::ios::binary);
    if (!in)
        return;

    const auto parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_object())
        data_ = parsed;
}

bool Settings::save() const
{
    std::lock_guard<std::mutex> lock(settingsFileMutex());
    return writeFileAtomically(utf8ToPath(path_), data_.dump(2));
}

std::string Settings::loadString(const std::string& key, const std::string& fallback) const
{
    const auto it = data_.find(key);
    if (it != data_.end() && it->is_string())
        return it->get<std::string>();

    return fallback;
}

void Settings::setString(const std::string& key, const std::string& value)
{
    data_[key] = value;
}

int Settings::loadInt(const std::string& key, int fallback) const
{
    const auto it = data_.find(key);
    if (it != data_.end() && it->is_number_integer())
        return it->get<int>();

    return fallback;
}

void Settings::setInt(const std::string& key, int value)
{
    data_[key] = value;
}

double Settings::loadDouble(const std::string& key, double fallback) const
{
    const auto it = data_.find(key);
    if (it != data_.end() && it->is_number())
        return it->get<double>();

    return fallback;
}

void Settings::setDouble(const std::string& key, double value)
{
    data_[key] = value;
}

nlohmann::json Settings::loadJson(const std::string& key, const nlohmann::json& fallback) const
{
    const auto it = data_.find(key);
    if (it != data_.end())
        return *it;

    return fallback;
}

void Settings::setJson(const std::string& key, const nlohmann::json& value)
{
    data_[key] = value;
}

int defaultUiZoom()
{
    Settings store;
    const int zoom = store.loadInt("ui_zoom", 100);
    return std::clamp(zoom, 75, 200);
}

void setDefaultUiZoom(int percent)
{
    Settings store;
    store.setInt("ui_zoom", std::clamp(percent, 75, 200));
    store.save();
}

} // namespace batteur::platform
