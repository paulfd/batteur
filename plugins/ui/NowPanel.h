#pragma once

#include "../core/Types.h"
#include "GestureLogic.h"
#include "Widgets.h"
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
    void setTapPressedVisual(bool pressed);
    bool isEditingBpm() const noexcept { return editingBpm_; }
    void finishBpmEdit(bool commit);

    std::function<void()> onBeginTempoEdit;
    std::function<void(int bpm)> onTempoChange;
    std::function<void()> onEndTempoEdit;
    std::function<void()> onResetTempo;
    std::function<void()> onTap;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;
    void mouseMove(const visage::MouseEvent& event) override;
    void mouseExit(const visage::MouseEvent& event) override;
    void mouseDown(const visage::MouseEvent& event) override;
    void mouseDrag(const visage::MouseEvent& event) override;
    void mouseUp(const visage::MouseEvent& event) override;

private:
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
    };

    Layout computeLayout() const;
    float bpmTextX(const Layout& l, float dpiScale) const;
    void beginBpmEdit();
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
    int lastScrubBpm_ = 120;

    OutlineButton slowerBtn_;
    OutlineButton quickerBtn_;
    ResetButton resetBtn_;
    OutlineButton tapBtn_;
    visage::TextEditor bpmEditor_;
    visage::Bounds bpmClickArea_;
};

} // namespace batteur::ui
