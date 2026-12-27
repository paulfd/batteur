#pragma once

#include "EditorHost.h"
#include "StandaloneSettings.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace batteur::ui {

struct EditorState {
    int zoom = 0; // percent, or 0 for user default
};

/**
 * @brief Visage window for the LV2/CLAP plugins and the standalone app.
 *
 * Modeled on sfizz-ui's Editor.h. Sizes are in logical/host units (points on macOS,
 * native pixels on Linux/Windows).
 */
class Editor {
public:
    /// False when rendering is unavailable (e.g., Linux without Vulkan).
    static bool supported();

    /// @param standalone standalone-only controls (kits, volume, audio, MIDI pedal), or null for plugins
    Editor(plugin::EditorHost& host, EditorState& state, StandaloneSettings* standalone = nullptr);
    ~Editor();

    bool attach(void* parent);
    void show();
    void hide();
    void setSize(uint32_t width, uint32_t height);
    void adjustSize(uint32_t& width, uint32_t& height) const;
    uint32_t width() const;
    uint32_t height() const;

    void* nativeWindow() const;

    // Linux host event-loop integration
    int fileDescriptor() const;
    void processEvents();

    // Standalone window lifecycle
    bool open(const std::string& title);
    void run();
    std::function<void()> onTimer;

    // Plugin resize negotiation
    std::function<bool()> onResizeRequest;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace batteur::ui
