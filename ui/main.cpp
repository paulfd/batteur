#include "AudioEngine.h"

#include "BeatDescription.h"

#include <GLFW/glfw3.h>
#include <cxxopts.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <optional>
#include <string>
#include <system_error>

namespace {

struct UiState {
    char sfzPath[4096] {};
    char beatPath[4096] {};
    std::string statusMessage;
    bool statusIsError { false };
    int activeAccentNote { -1 };
};

struct AppContext {
    batteur_ui::AudioEngine* engine;
    UiState* ui;
};

void setStatus(UiState& ui, std::string message, bool isError)
{
    ui.statusMessage = std::move(message);
    ui.statusIsError = isError;
}

bool loadBeatFromFile(batteur_ui::AudioEngine& engine, const char* path, UiState& ui)
{
    std::error_code ec;
    auto description = batteur::BeatDescription::buildFromFile(path, ec);
    if (ec || !description) {
        setStatus(ui, "Failed to load beat '" + std::string(path) + "': " + ec.message(), true);
        return false;
    }

    const std::string name = description->name;
    if (!engine.loadBeat(std::move(description))) {
        setStatus(ui, "Failed to load beat '" + std::string(path) + "': " + engine.lastError(), true);
        return false;
    }

    setStatus(ui, "Loaded beat '" + name + "' from " + path, false);
    return true;
}

bool loadSfzFromFile(batteur_ui::AudioEngine& engine, const char* path, UiState& ui)
{
    if (!engine.loadSfzFile(path)) {
        setStatus(ui, "Failed to load SFZ '" + std::string(path) + "': " + engine.lastError(), true);
        return false;
    }

    setStatus(ui, std::string("Loaded SFZ ") + path, false);
    return true;
}

std::string lowercaseExtension(const std::string& path)
{
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos)
        return {};

    std::string ext = path.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext;
}

void dropCallback(GLFWwindow* window, int count, const char** paths)
{
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    for (int i = 0; i < count; ++i) {
        const std::string path = paths[i];
        const auto ext = lowercaseExtension(path);
        if (ext == "sfz" || ext == "sf2" || ext == "sf3") {
            std::strncpy(ctx->ui->sfzPath, path.c_str(), sizeof(ctx->ui->sfzPath) - 1);
            ctx->ui->sfzPath[sizeof(ctx->ui->sfzPath) - 1] = '\0';
            loadSfzFromFile(*ctx->engine, path.c_str(), *ctx->ui);
        } else {
            std::strncpy(ctx->ui->beatPath, path.c_str(), sizeof(ctx->ui->beatPath) - 1);
            ctx->ui->beatPath[sizeof(ctx->ui->beatPath) - 1] = '\0';
            loadBeatFromFile(*ctx->engine, path.c_str(), *ctx->ui);
        }
    }
}

const char* stateName(batteur::Player::State state)
{
    switch (state) {
    case batteur::Player::State::Stopped: return "Stopped";
    case batteur::Player::State::Intro: return "Intro";
    case batteur::Player::State::Playing: return "Playing";
    case batteur::Player::State::Fill: return "Fill";
    case batteur::Player::State::Next: return "Next part";
    case batteur::Player::State::Ending: return "Ending";
    }
    return "?";
}

void drawFilesSection(batteur_ui::AudioEngine& engine, UiState& ui)
{
    ImGui::Text("Files");
    ImGui::Separator();

    const float loadButtonWidth = ImGui::CalcTextSize("Load").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float inputWidth = ImGui::GetContentRegionAvail().x - loadButtonWidth - ImGui::GetStyle().ItemSpacing.x;

    ImGui::Text("SFZ file");
    ImGui::SetNextItemWidth(inputWidth);
    ImGui::InputText("##sfzpath", ui.sfzPath, sizeof(ui.sfzPath));
    ImGui::SameLine();
    if (ImGui::Button("Load##sfz"))
        loadSfzFromFile(engine, ui.sfzPath, ui);

    ImGui::Text("Beat file");
    ImGui::SetNextItemWidth(inputWidth);
    ImGui::InputText("##beatpath", ui.beatPath, sizeof(ui.beatPath));
    ImGui::SameLine();
    if (ImGui::Button("Load##beat"))
        loadBeatFromFile(engine, ui.beatPath, ui);

    ImGui::Text("Loaded SFZ: %s", engine.sfzFile().empty() ? "(none)" : engine.sfzFile().c_str());

    if (!ui.statusMessage.empty()) {
        const auto color = ui.statusIsError ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f) : ImVec4(0.4f, 1.0f, 0.4f, 1.0f);
        ImGui::TextColored(color, "%s", ui.statusMessage.c_str());
    }

    if (!engine.audioDeviceRunning())
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Audio: %s", engine.lastError().c_str());
}

void drawBeatSection(batteur_ui::AudioEngine& engine)
{
    ImGui::Spacing();
    ImGui::Text("Beat");
    ImGui::Separator();

    const auto* beat = engine.beat();
    if (!beat) {
        ImGui::TextDisabled("No beat loaded");
        return;
    }

    ImGui::Text("Name: %s", beat->name.c_str());
    if (!beat->group.empty())
        ImGui::Text("Group: %s", beat->group.c_str());

    const auto showInfo = [](const char* label, const std::string& text) {
        if (!text.empty())
            ImGui::TextWrapped("%s: %s", label, text.c_str());
    };
    showInfo("Author", beat->author);
    showInfo("License", beat->license);
    showInfo("Source", beat->source);
    showInfo("Comment", beat->comment);

    ImGui::Text("Tempo: %.1f BPM", beat->bpm);
    ImGui::Text("Time signature: %d/%d (%.4g quarters per bar)",
        beat->signature.num, beat->signature.denom, beat->quartersPerBar);
    ImGui::Text("Intro: %s, ending: %s, break: %s",
        beat->intro ? "yes" : "no", beat->ending ? "yes" : "no", beat->breakFill ? "yes" : "no");
    ImGui::Text("Parts: %d", static_cast<int>(beat->parts.size()));

    const int currentPart = engine.player().getPartIndex();
    for (size_t i = 0; i < beat->parts.size(); ++i) {
        const auto& part = beat->parts[i];
        const bool isCurrent = static_cast<int>(i) == currentPart;
        if (isCurrent)
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.9f, 0.3f, 1.0f));

        if (part.accent) {
            ImGui::BulletText("%s: %d fill(s)%s, accent %u", part.name.c_str(),
                static_cast<int>(part.fills.size()), part.transition ? ", with transition" : "",
                static_cast<unsigned>(part.accent->number));
        } else {
            ImGui::BulletText("%s: %d fill(s)%s", part.name.c_str(),
                static_cast<int>(part.fills.size()), part.transition ? ", with transition" : "");
        }

        if (isCurrent) {
            ImGui::SameLine();
            ImGui::TextDisabled("(current)");
            ImGui::PopStyleColor();
        }
    }
}

// One slot per beat of the bar. Played beats stay on until the bar wraps around
// and clears them; the current beat is outlined and shows a very subtle fill for
// the continuous position within that beat.
void beatSlotsWidget(batteur_ui::AudioEngine& engine)
{
    auto& player = engine.player();
    const auto* beat = engine.beat();
    const int numBeats = std::clamp(beat ? beat->signature.num : 4, 1, 32);
    const double barPosition = player.getBarPosition(); // in beats, within [0, numBeats)
    const bool playing = player.getState() != batteur::Player::State::Stopped;
    const int currentBeat = playing ? std::clamp(static_cast<int>(barPosition), 0, numBeats - 1) : -1;
    const float beatFraction = playing ? static_cast<float>(barPosition - std::floor(barPosition)) : 0.0f;

    const float height = ImGui::GetFrameHeight();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, height)); // reserve the space

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const float rounding = ImGui::GetStyle().FrameRounding;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float slotWidth = (width - spacing * (numBeats - 1)) / numBeats;
    const ImU32 trackColor = ImGui::GetColorU32(ImGuiCol_FrameBg);
    const ImU32 outlineColor = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive);
    const ImU32 onColor = ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, accent.w * 0.45f));
    const ImU32 fillColor = ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, accent.w * 0.25f));

    for (int i = 0; i < numBeats; ++i) {
        const ImVec2 p0(pos.x + i * (slotWidth + spacing), pos.y);
        const ImVec2 p1(p0.x + slotWidth, pos.y + height);
        drawList->AddRectFilled(p0, p1, trackColor, rounding);
        if (i < currentBeat) {
            // Played beats stay on until the bar wraps around and clears them
            drawList->AddRectFilled(p0, p1, onColor, rounding);
        }
        if (i == currentBeat) {
            drawList->AddRectFilled(p0, ImVec2(p0.x + slotWidth * beatFraction, p1.y), fillColor, rounding);
            drawList->AddRect(p0, p1, outlineColor, rounding, 0, 1.5f);
        }
    }
}

void drawPlaybackSection(batteur_ui::AudioEngine& engine)
{
    ImGui::Spacing();
    ImGui::Text("Playback");
    ImGui::Separator();

    auto& player = engine.player();
    const auto* beat = engine.beat();

    ImGui::Text("State: %s", stateName(player.getState()));

    double bpm = player.getTempo();
    const double minBpm = 40.0;
    const double maxBpm = 240.0;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::SliderScalar("Tempo (BPM)", ImGuiDataType_Double, &bpm, &minBpm, &maxBpm, "%.1f"))
        player.setTempo(bpm);

    const int partIndex = player.getPartIndex();
    if (beat && partIndex >= 0 && partIndex < static_cast<int>(beat->parts.size()))
        ImGui::Text("Part: %s (%d/%d)", beat->parts[partIndex].name.c_str(),
            partIndex + 1, static_cast<int>(beat->parts.size()));

    ImGui::Text("Fill index: %d", player.getFillIndex());
    ImGui::Text("Active voices: %d", engine.activeVoices());

    ImGui::Text("Position in bar:");
    beatSlotsWidget(engine);
    ImGui::Text("Position in sequence: %.2f quarters", player.getSequencePosition());
}

void drawControls(batteur_ui::AudioEngine& engine, UiState& ui)
{
    ImGui::Separator();

    // Pin the button row to the bottom of the window
    const float rowHeight = ImGui::GetFrameHeightWithSpacing();
    const float spare = ImGui::GetContentRegionAvail().y - rowHeight;
    if (spare > 0.0f)
        ImGui::Dummy(ImVec2(0.0f, spare));

    auto& player = engine.player();
    const auto* beat = engine.beat();
    ImGui::BeginDisabled(beat == nullptr);
    if (ImGui::Button("Start"))
        player.start();

    ImGui::SameLine();
    if (ImGui::Button("Fill"))
        player.fillIn();

    ImGui::SameLine();
    ImGui::BeginDisabled(beat == nullptr || !beat->breakFill);
    if (ImGui::Button("Break"))
        player.playBreak();

    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Next part"))
        player.next();

    ImGui::SameLine();
    ImGui::Button("Accent");
    if (beat != nullptr && ImGui::IsItemActivated()) {
        uint8_t note { 49 };
        float velocity { batteur::Accent::defaultVelocity };
        const int partIndex = player.getPartIndex();
        if (partIndex >= 0 && partIndex < static_cast<int>(beat->parts.size())
            && beat->parts[partIndex].accent) {
            note = beat->parts[partIndex].accent->number;
            velocity = beat->parts[partIndex].accent->velocity;
        }
        engine.noteOn(note, velocity);
        ui.activeAccentNote = note;
    } else if (!ImGui::IsItemActive() && ui.activeAccentNote >= 0) {
        engine.noteOff(static_cast<uint8_t>(ui.activeAccentNote));
        ui.activeAccentNote = -1;
    }

    ImGui::SameLine();
    if (ImGui::Button("End"))
        player.stop();

    ImGui::SameLine();
    if (ImGui::Button("All off")) {
        ui.activeAccentNote = -1;
        engine.allOff();
    }

    ImGui::EndDisabled();
}

void drawUi(batteur_ui::AudioEngine& engine, UiState& ui)
{
    // No panel: the UI fills the whole viewport
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar
        | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus
        | ImGuiWindowFlags_NoNavFocus;
    ImGui::Begin("Batteur dev UI", nullptr, flags);

    drawFilesSection(engine, ui);
    drawBeatSection(engine);
    drawPlaybackSection(engine);
    drawControls(engine, ui);

    ImGui::End();
}

void glfwErrorCallback(int error, const char* description)
{
    std::fprintf(stderr, "GLFW error %d: %s\n", error, description);
}

}

int main(int argc, char** argv)
{
    cxxopts::Options options("batteur-ui",
        "Batteur development UI: plays a beat description through an SFZ instrument on the default audio output.");
    options.add_options()
        ("b,beat", "Batteur beat description file (JSON or Yamaha style)", cxxopts::value<std::string>())
        ("s,sfz", "SFZ instrument file to load", cxxopts::value<std::string>())
        ("r,sample-rate", "Audio sample rate in Hz", cxxopts::value<double>()->default_value("48000"))
        ("h,help", "Print this help");

    std::optional<cxxopts::ParseResult> parsed;
    try {
        parsed = options.parse(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n\n%s\n", e.what(), options.help().c_str());
        return 2;
    }
    const auto& args = *parsed;

    if (args.count("help") > 0) {
        std::cout << options.help() << '\n';
        return 0;
    }

    const double sampleRate = args["sample-rate"].as<double>();

    batteur_ui::AudioEngine engine;
    if (!engine.init(sampleRate))
        std::fprintf(stderr, "warning: %s; the UI will run silently\n", engine.lastError().c_str());

    UiState ui;
    if (args.count("beat") > 0) {
        const std::string beatPath = args["beat"].as<std::string>();
        std::strncpy(ui.beatPath, beatPath.c_str(), sizeof(ui.beatPath) - 1);
        if (loadBeatFromFile(engine, ui.beatPath, ui)) {
            std::printf("%s\n", ui.statusMessage.c_str());
            std::fflush(stdout);
        } else {
            std::fprintf(stderr, "%s\n", ui.statusMessage.c_str());
            std::fflush(stderr);
        }
    }
    if (args.count("sfz") > 0) {
        const std::string sfzPath = args["sfz"].as<std::string>();
        std::strncpy(ui.sfzPath, sfzPath.c_str(), sizeof(ui.sfzPath) - 1);
        if (loadSfzFromFile(engine, ui.sfzPath, ui)) {
            std::printf("%s\n", ui.statusMessage.c_str());
            std::fflush(stdout);
        } else {
            std::fprintf(stderr, "%s\n", ui.statusMessage.c_str());
            std::fflush(stderr);
        }
    }

    glfwSetErrorCallback(glfwErrorCallback);
    if (!glfwInit()) {
        std::fprintf(stderr, "failed to initialize GLFW (is there a display?)\n");
        return 1;
    }

#if defined(__APPLE__)
    const char* glslVersion = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    const char* glslVersion = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif

    constexpr int windowWidth = 480;
    constexpr int windowHeight = 620;
    GLFWwindow* window = glfwCreateWindow(windowWidth, windowHeight, "Batteur dev UI", nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "failed to create the GLFW window\n");
        glfwTerminate();
        return 1;
    }

    // Center the window on the primary monitor and bring it to the front once
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) {
        if (const GLFWvidmode* mode = glfwGetVideoMode(monitor)) {
            glfwSetWindowPos(window,
                (mode->width - windowWidth) / 2,
                (mode->height - windowHeight) / 2);
        }
    }
    glfwFocusWindow(window);

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glslVersion);

    AppContext ctx { &engine, &ui };
    glfwSetWindowUserPointer(window, &ctx);
    glfwSetDropCallback(window, dropCallback);

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        drawUi(engine, ui);

        ImGui::Render();
        int displayW = 0;
        int displayH = 0;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        glViewport(0, 0, displayW, displayH);
        glClearColor(0.12f, 0.12f, 0.14f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    engine.shutdown();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
