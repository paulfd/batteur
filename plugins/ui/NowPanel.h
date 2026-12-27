#pragma once

#include "../core/Types.h"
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
    void setPlayback(const plugin::PlaybackState& state, int comingPartIndex, bool tempoSynced);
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
    void mouseDown(const visage::MouseEvent& event) override;

private:
    void beginBpmEdit();

    float scale_ = 1.0f;
    std::string beatTitle_;
    std::string nextBeatText_;
    std::vector<plugin::PartInfo> parts_;
    int currentPart_ = 0;
    int comingPart_ = -1;
    int bpm_ = 120;
    int beatOwnBpm_ = 120;
    bool tempoCustomized_ = false;
    bool tempoSynced_ = false;
    bool editingBpm_ = false;

    OutlineButton slowerBtn_;
    OutlineButton quickerBtn_;
    OutlineButton resetBtn_;
    OutlineButton tapBtn_;
    RangeSlider tempoSlider_;
    visage::TextEditor bpmEditor_;
    visage::Bounds bpmClickArea_;
};

} // namespace batteur::ui
