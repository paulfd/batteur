#pragma once

#include "../core/Types.h"
#include "EditorHost.h"
#include "GestureLogic.h"
#include "Widgets.h"
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <visage/ui.h>
#include <visage/widgets.h>

namespace batteur::ui {

class NowPanel : public visage::Frame {
public:
    NowPanel();

    void setScale(float scale);
    void setBeat(const std::shared_ptr<const plugin::BeatInfo>& info, const plugin::BeatStatus& status);
    void setPlayback(const plugin::PlaybackState& state, int comingPartIndex, bool tempoSynced, int comingHoldTier);
    void setFeel(const plugin::EditorHost& host, double now);
    void setTapPressedVisual(bool pressed);
    /// What to tell about the slider that moves, or an empty text
    const char* hint(plugin::Status status) const;
    bool isEditingBpm() const noexcept { return editingBpm_; }
    void finishBpmEdit(bool commit);

    std::function<void()> onBeginTempoEdit;
    std::function<void(int bpm)> onTempoChange;
    std::function<void()> onEndTempoEdit;
    std::function<void()> onResetTempo;
    std::function<void()> onTap;
    std::function<void(plugin::ParamId)> onBeginFeelEdit;
    std::function<void(plugin::ParamId, float)> onFeelChange;
    std::function<void(plugin::ParamId)> onEndFeelEdit;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;
    void mouseMove(const visage::MouseEvent& event) override;
    void mouseExit(const visage::MouseEvent& event) override;
    void mouseDown(const visage::MouseEvent& event) override;
    void mouseDrag(const visage::MouseEvent& event) override;
    void mouseUp(const visage::MouseEvent& event) override;

private:
    /// The middle is the default
    struct FeelControl {
        plugin::ParamId param;
        const char* low;
        const char* high;
        RangeSlider slider { -1.0f, 1.0f, 0.01f };
        float last = 0.0f;
    };

    struct Layout {
        float w = 0.0f;
        float h = 0.0f;
        float partRowH = 0.0f;
        float partsH = 0.0f;
        float bpmRowH = 0.0f;
        float tempoY = 0.0f;
        float stepW = 0.0f;
        float bpmBoxW = 0.0f;
        float resetSize = 0.0f;
        float tapW = 0.0f;
        bool showTapKey = true;
        float titleW = 0.0f;
        float titleRowH = 0.0f;
        float titleY = 0.0f; // Of its last line
        float feelRowH = 0.0f;
        bool wordsBelow = true; // Or else on each side of the sliders
        float feelY = 0.0f;
        std::vector<std::string> titleLines;
    };

    Layout computeLayout() const;
    float bpmTextX(const Layout& l) const;
    void beginBpmEdit();
    void resetFeel();
    void updateCursor(float x, float y);

    float scale_ = 1.0f;
    std::string beatTitle_;
    std::string nextBeatText_;
    std::vector<plugin::PartInfo> parts_;
    int currentPart_ = 0;
    int comingPart_ = -1;
    int comingTier_ = 1;
    int bpm_ = 120;
    int beatOwnBpm_ = 120;
    bool tempoCustomized_ = false;
    bool tempoSynced_ = false;
    bool editingBpm_ = false;
    TempoScrubber scrubber_;

    OutlineButton slowerBtn_;
    OutlineButton quickerBtn_;
    ResetButton resetBtn_;
    OutlineButton tapBtn_;
    OutlineButton resetFeelBtn_;
    std::array<FeelControl, 3> feel_ { {
        { plugin::ParamId::Busyness, "Simpler", "Busier" },
        { plugin::ParamId::Intensity, "Softer", "Harder" },
        { plugin::ParamId::Tightness, "Looser", "Tighter" },
    } };
    const FeelControl* moving_ = nullptr;
    float change_ = 0.0f;
    static constexpr double kHintDuration = 1.5; // In seconds
    double hintEnd_ = 0.0; // 0 while a pointer holds the slider
    bool isFeelKnown_ = false;
    visage::TextEditor bpmEditor_;
    visage::Bounds bpmClickArea_;
};

} // namespace batteur::ui
