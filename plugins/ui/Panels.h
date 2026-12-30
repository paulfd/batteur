#pragma once

#include "../core/Types.h"
#include "EditorHost.h"
#include "StandaloneSettings.h"
#include "Widgets.h"
#include <functional>
#include <memory>
#include <string>
#include <visage/ui.h>

namespace batteur::ui {

inline constexpr const char* kKitsUrl = "https://github.com/paulfd/batteur/tree/master/web/site/kits";

class HeaderBar : public visage::Frame {
public:
    explicit HeaderBar(bool standalone);

    void setScale(float scale);
    void setMidiInfo(bool connected, const std::string& label, bool flash);

    std::function<void()> onAbout;
    std::function<void()> onMidi;
    std::function<void()> onAudio;
    std::function<void()> onSettings;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;
    void mouseDown(const visage::MouseEvent& event) override;

private:
    bool standalone_ = false;
    float scale_ = 1.0f;
    visage::Bounds aboutLink_;
    OutlineButton midiBtn_;
    OutlineButton audioBtn_;
    OutlineButton settingsBtn_;
};

class SoundOrSyncPanel : public visage::Frame {
public:
    SoundOrSyncPanel(plugin::EditorHost& host, StandaloneSettings* standalone);

    void setScale(float scale);
    void refresh();

    std::function<void(SelectBox&, const std::vector<SelectBox::Option>&)> onOpenMenu;
    std::function<void()> onLoadSfz;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;

private:
    plugin::EditorHost& host_;
    StandaloneSettings* standalone_;
    float scale_ = 1.0f;

    // Standalone controls
    RangeSlider volumeSlider_;
    SelectBox kitSelect_;
    bool kitLoading_ = false;
    std::string kitError_;

    // Plugin controls
    ToggleButton tempoSyncToggle_;
    ToggleButton transportSyncToggle_;
};

std::unique_ptr<DialogFrame> createAboutDialog(
    const std::shared_ptr<const plugin::BeatInfo>& beat,
    size_t numBundledBeats,
    float scale,
    std::function<void()> onClose);

std::unique_ptr<DialogFrame> createMidiDialog(
    StandaloneSettings& standalone,
    ModalOverlay& overlay,
    float scale,
    std::function<void()> onClose);

std::unique_ptr<DialogFrame> createAudioDialog(
    StandaloneSettings& standalone,
    ModalOverlay& overlay,
    float scale,
    std::function<void()> onClose);

std::unique_ptr<DialogFrame> createPluginSettingsDialog(
    plugin::EditorHost& host,
    int currentZoom,
    ModalOverlay& overlay,
    float scale,
    std::function<void(int)> onZoom,
    std::function<void()> onClose);

} // namespace batteur::ui
