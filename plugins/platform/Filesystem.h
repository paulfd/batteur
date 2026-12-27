#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>

#if defined(_WIN32)
#include <shlobj.h>
#include <windows.h>
#endif

namespace batteur::platform {

namespace fs = std::filesystem;

inline fs::path utf8ToPath(const std::string& utf8)
{
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
#else
    return fs::u8path(utf8);
#endif
}

inline std::string pathToUtf8(const fs::path& path)
{
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

inline fs::path folderOf(const std::string& utf8Path)
{
    if (utf8Path.empty())
        return {};

    return utf8ToPath(utf8Path).parent_path();
}

inline fs::path configDir()
{
#if defined(_WIN32)
    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        fs::path dir(appData);
        CoTaskMemFree(appData);
        return dir / "paulfd" / "batteur";
    }
    const char* env = std::getenv("APPDATA");
    return (env && *env) ? fs::path(env) / "paulfd" / "batteur" : fs::path(".");
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    return (home && *home) ? fs::path(home) / "Library" / "Application Support" / "paulfd" / "batteur" : fs::path(".");
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg)
        return fs::path(xdg) / "paulfd" / "batteur";

    const char* home = std::getenv("HOME");
    return (home && *home) ? fs::path(home) / ".config" / "paulfd" / "batteur" : fs::path(".");
#endif
}

inline fs::path userBeatsDir()
{
#if defined(_WIN32)
    return configDir() / "beats";
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    return (home && *home) ? fs::path(home) / "Library" / "Application Support" / "batteur" / "beats" : fs::path(".");
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    if (xdg && *xdg)
        return fs::path(xdg) / "batteur" / "beats";

    const char* home = std::getenv("HOME");
    return (home && *home) ? fs::path(home) / ".local" / "share" / "batteur" / "beats" : fs::path(".");
#endif
}

inline std::string settingsPath()
{
    return pathToUtf8(configDir() / "settings.json");
}

inline std::string sessionPath()
{
    return pathToUtf8(configDir() / "standalone.session");
}

} // namespace batteur::platform
