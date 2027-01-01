#include "App.h"
#include "Audio.h"
#include "KitManager.h"
#include "MidiMapper.h"
#include "../platform/Filesystem.h"
#include "../platform/Settings.h"
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using batteur::standalone::App;
using batteur::standalone::AudioOutput;
using batteur::standalone::KitManager;

namespace {

std::string makeTempDir(const std::string& name)
{
    const auto dir = fs::temp_directory_path() / ("batteur_test_" + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir.string();
}

void waitForKit(KitManager& kits, int timeoutMs = 10000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (kits.loading() && std::chrono::steady_clock::now() < deadline) {
        kits.flushRetired();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    kits.flushRetired();
}

float renderPeak(KitManager& kits, int blocks = 20, int blockFrames = 256)
{
    std::vector<float> left(static_cast<size_t>(blockFrames), 0.0f);
    std::vector<float> right(static_cast<size_t>(blockFrames), 0.0f);
    float peak = 0.0f;
    for (int b = 0; b < blocks; ++b) {
        kits.renderBlock(left.data(), right.data(), blockFrames);
        for (int i = 0; i < blockFrames; ++i)
            peak = std::max(peak, std::max(std::abs(left[i]), std::abs(right[i])));
    }
    return peak;
}

} // namespace

TEST_CASE("Standalone MIDI taps follow the active beat across meter changes", "[standalone][tap]")
{
    using namespace std::chrono_literals;
    using batteur::standalone::MidiMapper;
    using batteur::standalone::MidiMessage;

    App app({}, {});
    app.midiMapper().setMapping(MidiMapper::Control::Tap, MidiMapper::Mapping { MidiMapper::Type::Note, 60, 0 });
    app.editorHost().loadBundledBeat("Rock Ballad.json");
    AudioOutput::Client& audio = app;
    audio.prepareAudio(48000);
    float output[512] {};
    const auto start = MidiMessage::Clock::now();
    const auto tap = [&](std::chrono::milliseconds offset) {
        app.injectMidi(0x90, 60, 100, start + offset);
        app.injectMidi(0x80, 60, 0, start + offset + 10ms);
        audio.renderAudio(output, 256);
        return app.editorHost().playbackState().effectiveTempo;
    };

    tap(0ms);
    REQUIRE(tap(1000ms) == 90.0f);
    app.editorHost().loadBundledBeat("Rock.json");
    audio.renderAudio(output, 256);
    const auto rockTempo = app.editorHost().playbackState().effectiveTempo;
    REQUIRE(tap(1250ms) == rockTempo);
    REQUIRE(tap(1650ms) == 150.0f);
    audio.finishAudio();
}

TEST_CASE("AudioOutput enumerates systems and opens Null device", "[standalone][audio]")
{
    const auto systems = AudioOutput::systems();
    REQUIRE(!systems.empty());

    struct DummyClient final : AudioOutput::Client {
        void prepareAudio(uint32_t) override {}
        void renderAudio(float* out, uint32_t frames) override
        {
            std::fill(out, out + frames * 2, 0.0f);
        }
        void finishAudio() override {}
    } client;

    AudioOutput audio(client);
    AudioOutput::Settings bad;
    bad.system = "Null";
    bad.device = "Nonexistent Device Name 12345";
    audio.open(bad); // should fall back or report status without crashing
    audio.close();

    AudioOutput::Settings nullSettings;
    nullSettings.system = "Null";
    audio.open(nullSettings);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    REQUIRE(audio.running());
    audio.close();
}

TEST_CASE("KitManager loads bundled Tiny_Black_Pearl, plays audio, silences, and switches kits live", "[standalone][kit]")
{
    KitManager kits;
    kits.prepare(48000.0);
    REQUIRE(kits.kits().size() == 4);

    kits.requestKit("Tiny_Black_Pearl");
    waitForKit(kits);
    REQUIRE(kits.lastError().empty());
    renderPeak(kits, 1); // promote ready_ kit to active_ on the audio thread

    kits.noteOn(0, 36, 0.9f);
    REQUIRE(renderPeak(kits, 16) > 0.01f);

    kits.requestSilence();
    renderPeak(kits, 2); // drain fade-out
    REQUIRE(renderPeak(kits, 8) < 0.001f);

    // Live switch to second kit while notes play
    kits.noteOn(0, 38, 0.9f);
    kits.requestKit("Tiny_Red_Zeppelin");
    waitForKit(kits);
    REQUIRE(kits.lastError().empty());
    REQUIRE(kits.currentKitId() == "Tiny_Red_Zeppelin");
    renderPeak(kits, 1); // promote ready_ kit to active_
    kits.noteOn(0, 36, 0.9f);
    REQUIRE(renderPeak(kits, 16) > 0.01f);
}

TEST_CASE("Standalone App plays via Null audio, handles MIDI CC 64, learn, bar-line swap, and session persistence", "[standalone][app]")
{
    const std::string dir = makeTempDir("standalone_app");
    const std::string sessionFile = (fs::path(dir) / "standalone.session").string();

    {
        App::Settings settings;
        settings.audio.system = "Null";
        settings.kitId = "Tiny_Black_Pearl";
        App app(settings, sessionFile);
        app.start({}, {}, 48000.0);
        waitForKit(app.kitManager());
        REQUIRE(app.kitError().empty());

        // Trigger start via default MIDI sustain pedal CC 64
        app.injectMidi(0xb0, 64, 127);
        app.injectMidi(0xb0, 64, 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        app.update();
        REQUIRE(app.editorHost().playbackState().status != batteur::plugin::Status::Stopped);

        // Bar-line beat swap queued while playing
        app.editorHost().loadBundledBeat("Jazz Waltz.json");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        app.update();
        const auto bs = app.editorHost().beatStatus();
        const auto pb = app.editorHost().playbackState();
        CAPTURE(bs.idOrPath, bs.hasPending, bs.pendingIdOrPath, bs.failed, bs.error,
            static_cast<int>(pb.status), pb.barPosition, pb.effectiveTempo);
        REQUIRE(bs.hasPending);
        app.editorHost().cancelPendingBeat();
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        app.update();
        REQUIRE(!app.editorHost().beatStatus().hasPending);

        // MIDI learn
        app.beginMidiLearn(batteur::ui::StandaloneSettings::MidiControl::Accent);
        app.injectMidi(0x90, 60, 100);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        app.update();
        REQUIRE(!app.isLearningMidi(batteur::ui::StandaloneSettings::MidiControl::Accent));
        REQUIRE(app.hasMidiMapping(batteur::ui::StandaloneSettings::MidiControl::Accent));

        // A modulation wheel on a slider, over a part of it
        using MidiControl = batteur::ui::StandaloneSettings::MidiControl;
        app.beginMidiLearn(MidiControl::Busyness);
        app.injectMidi(0xb0, 1, 10);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        REQUIRE(app.hasMidiMapping(MidiControl::Busyness));
        app.setMidiRange(MidiControl::Busyness, { 0, 50 });
        app.injectMidi(0xb0, 1, 127);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        app.update();
        REQUIRE(app.editorHost().paramValue(batteur::plugin::ParamId::Busyness) == 0.5f);

        app.saveSessionNow();
        REQUIRE(fs::exists(sessionFile));
    }

    // Corrupt session recovery
    {
        std::ofstream corrupt(sessionFile, std::ios::binary | std::ios::trunc);
        corrupt << "{ not valid json";
    }
    {
        App::Settings settings;
        settings.audio.system = "Null";
        App app(settings, sessionFile);
        app.start({}, {}, 48000.0);
        waitForKit(app.kitManager());
        REQUIRE(app.kitError().empty());
        app.saveSessionNow();
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("Standalone disables host sync, persists learned MIDI, uses kitId for bundled kits, and respects volume on silence", "[standalone][regression]")
{
    const std::string dir = makeTempDir("standalone_regressions");
    const std::string sessionFile = (fs::path(dir) / "standalone.session").string();

    // Bug #21: preferred sampleRate is forwarded to AudioOutput
    {
        struct RateClient final : AudioOutput::Client {
            uint32_t rate = 0;
            void prepareAudio(uint32_t sr) override { rate = sr; }
            void renderAudio(float* out, uint32_t frames) override { std::fill(out, out + frames * 2, 0.0f); }
            void finishAudio() override {}
        } client;
        AudioOutput audio(client);
        AudioOutput::Settings s;
        s.system = "Null";
        s.sampleRate = 44100;
        if (audio.open(s)) {
            REQUIRE(client.rate == 44100u);
            audio.close();
        }
    }

    // Bug #13 & #20: silence fade respects volume, and bundled kit clears sfzPath
    {
        KitManager kits;
        kits.prepare(48000.0);
        kits.setVolume(0.1f);
        kits.requestKit("Tiny_Black_Pearl");
        waitForKit(kits);
        REQUIRE(kits.currentKitId() == "Tiny_Black_Pearl");
        REQUIRE(kits.sfzPath().empty());

        renderPeak(kits, 2); // promote kit & settle volume
        kits.noteOn(0, 36, 1.0f);
        const float normalPeak = renderPeak(kits, 4);
        REQUIRE(normalPeak > 0.005f);

        kits.noteOn(0, 36, 1.0f);
        kits.requestSilence();
        const float fadePeak = renderPeak(kits, 1);
        REQUIRE(fadePeak < 0.25f);
    }

    // Bug #5 & #17c: host sync stays off and learned MIDI triggers onSettingsChanged
    {
        App::Settings settings;
        settings.audio.system = "Null";
        settings.kitId = "Tiny_Black_Pearl";
        App app(settings, sessionFile);
        bool settingsSaved = false;
        nlohmann::json savedMappings;
        app.onSettingsChanged = [&](const App::Settings& updated) {
            settingsSaved = true;
            savedMappings = updated.midiMappings;
        };
        app.start({}, {}, 48000.0);
        waitForKit(app.kitManager());

        REQUIRE(app.editorHost().paramValue(batteur::plugin::ParamId::TempoSync) == 0.0f);
        REQUIRE(app.editorHost().paramValue(batteur::plugin::ParamId::TransportSync) == 0.0f);

        app.editorHost().loadBundledBeat("Reggae.json");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        app.update();
        REQUIRE(app.editorHost().playbackState().effectiveTempo == 78.0f);

        // Learn Accent via MIDI note 60 and ensure onSettingsChanged fires
        app.beginMidiLearn(batteur::ui::StandaloneSettings::MidiControl::Accent);
        app.injectMidi(0x90, 60, 100);
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        app.update();
        REQUIRE(settingsSaved);
        REQUIRE(savedMappings.contains("accent"));
        REQUIRE(!savedMappings["accent"].is_null());

        app.saveSessionNow();
    }

    // Reloading session keeps TempoSync off and Reggae at 78 BPM
    {
        App::Settings settings;
        settings.audio.system = "Null";
        App app(settings, sessionFile);
        app.start({}, {}, 48000.0);
        waitForKit(app.kitManager());
        REQUIRE(app.editorHost().paramValue(batteur::plugin::ParamId::TempoSync) == 0.0f);
        REQUIRE(app.editorHost().paramValue(batteur::plugin::ParamId::TransportSync) == 0.0f);
        REQUIRE(app.editorHost().playbackState().effectiveTempo == 78.0f);
    }

    // Bug #18: reloading Settings before writing preserves ui_zoom
    {
        const std::string settingsFile = (fs::path(dir) / "settings.json").string();
        batteur::platform::Settings first(settingsFile);
        first.setInt("ui_zoom", 125);
        REQUIRE(first.save());

        batteur::platform::Settings second(settingsFile);
        second.setDouble("volume", 0.5);
        REQUIRE(second.save());

        batteur::platform::Settings verify(settingsFile);
        REQUIRE(verify.loadInt("ui_zoom", 100) == 125);
        REQUIRE(verify.loadDouble("volume", 0.0) == 0.5);
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
}
