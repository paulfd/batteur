#include "../platform/Filesystem.h"
#include "../platform/Settings.h"
#include "../ui/Editor.h"
#include "App.h"
#include "Platform.h"
#include <algorithm>
#include <cstdlib>
#include <cxxopts.hpp>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using batteur::standalone::App;

std::string lowercaseExtension(const std::string& path)
{
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos)
        return {};

    std::string ext = path.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    });
    return ext;
}

std::string sessionPath()
{
    const auto dir = batteur::platform::configDir();
    if (dir.empty())
        return {};

    return (dir / "standalone.session").string();
}

App::Settings loadSettings(batteur::platform::Settings& store)
{
    App::Settings settings;
    settings.audio.system = store.loadString("audio.system");
    settings.audio.device = store.loadString("audio.device");
    settings.audio.bufferSize = static_cast<uint32_t>(std::max(0, store.loadInt("audio.bufferSize", 0)));
    settings.midiInput = store.loadString("midi.input", batteur::standalone::MidiInputs::kAll);
    settings.volume = static_cast<float>(std::clamp(store.loadDouble("volume", 0.8), 0.0, 1.0));
    settings.kitId = store.loadString("kit.id", "Tiny_Black_Pearl");
    settings.sfzPath = store.loadString("kit.sfzPath");
    settings.midiMappings = store.loadJson("midi.mappings", nlohmann::json::object());
    return settings;
}

void saveSettings(batteur::platform::Settings& store, const App::Settings& settings)
{
    store.setString("audio.system", settings.audio.system);
    store.setString("audio.device", settings.audio.device);
    store.setInt("audio.bufferSize", static_cast<int>(settings.audio.bufferSize));
    store.setString("midi.input", settings.midiInput);
    store.setDouble("volume", settings.volume);
    store.setString("kit.id", settings.kitId);
    store.setString("kit.sfzPath", settings.sfzPath);
    store.setJson("midi.mappings", settings.midiMappings);
    store.save();
}

} // namespace

int main(int argc, char* argv[])
{
    const auto rawArgs = batteur::standalone::platform::commandLine(argc, argv);
    std::vector<const char*> cargs;
    cargs.reserve(rawArgs.size());
    for (const auto& s : rawArgs)
        cargs.push_back(s.c_str());

    cxxopts::Options options("batteur", "Interactive drum machine powered by batteur and sfizz");
    options.add_options()
        ("b,beat", "Initial beat file (.json, .sty, .prs)", cxxopts::value<std::string>())
        ("s,sfz", "Initial SFZ drum kit (.sfz)", cxxopts::value<std::string>())
        ("r,sample-rate", "Preferred sample rate in Hz", cxxopts::value<double>()->default_value("0"))
        ("v,version", "Print version and exit")
        ("h,help", "Print help and exit")
        ("files", "Beat or SFZ files", cxxopts::value<std::vector<std::string>>());
    options.parse_positional({ "files" });

    cxxopts::ParseResult result;
    try {
        result = options.parse(static_cast<int>(cargs.size()), cargs.data());
    } catch (const std::exception& e) {
        batteur::standalone::platform::showError(e.what());
        return EXIT_FAILURE;
    }

    if (result.count("help")) {
        std::cout << options.help() << '\n';
        return EXIT_SUCCESS;
    }

    if (result.count("version")) {
        std::cout << "batteur " << BATTEUR_PLUGIN_VERSION << '\n';
        return EXIT_SUCCESS;
    }

    std::string beatPath = result.count("beat") ? result["beat"].as<std::string>() : std::string();
    std::string sfzPath = result.count("sfz") ? result["sfz"].as<std::string>() : std::string();
    const double sampleRate = result["sample-rate"].as<double>();

    if (result.count("files")) {
        for (const auto& file : result["files"].as<std::vector<std::string>>()) {
            const std::string ext = lowercaseExtension(file);
            if (ext == "sfz") {
                if (sfzPath.empty())
                    sfzPath = file;
            } else if (beatPath.empty()) {
                beatPath = file;
            }
        }
    }

    if (!batteur::ui::Editor::supported()) {
        batteur::standalone::platform::showError(
            "Unable to initialize graphics renderer (Vulkan is required on Linux).");
        return EXIT_FAILURE;
    }

    batteur::platform::Settings store;
    store.load();
    App::Settings settings = loadSettings(store);

    App app(settings, sessionPath());
    app.onSettingsChanged = [&store](const App::Settings& updated) {
        saveSettings(store, updated);
    };
    app.start(beatPath, sfzPath, sampleRate);

    batteur::ui::EditorState editorState;
    editorState.zoom = batteur::platform::defaultUiZoom();

    batteur::ui::Editor editor(app.editorHost(), editorState, &app);
    editor.onTimer = [&app] { app.update(); };

    if (!editor.open("batteur")) {
        batteur::standalone::platform::showError("Failed to open application window.");
        return EXIT_FAILURE;
    }

    batteur::standalone::platform::setUpWindow(editor.nativeWindow());
    editor.run();

    app.saveSessionNow();
    return EXIT_SUCCESS;
}

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    return main(__argc, __argv);
}
#endif
