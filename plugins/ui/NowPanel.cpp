#include "NowPanel.h"
#include "GestureLogic.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace batteur::ui {

using visage::Canvas;
using visage::Font;

NowPanel::NowPanel()
    : slowerBtn_("\u2212")
    , quickerBtn_("+")
    , resetBtn_("\u21ba")
    , tapBtn_("Tap", "T")
    , tempoSlider_(plugin::kMinTempo, plugin::kMaxTempo, 1.0f)
{
    slowerBtn_.setBordered(false);
    slowerBtn_.setFontSize(18.0f);
    slowerBtn_.setTextColor(theme::kSoft);
    quickerBtn_.setBordered(false);
    quickerBtn_.setFontSize(18.0f);
    quickerBtn_.setTextColor(theme::kSoft);
    resetBtn_.setBordered(false);
    resetBtn_.setFontSize(16.0f);
    resetBtn_.setTextColor(theme::kSoft);

    addChild(slowerBtn_);
    addChild(quickerBtn_);
    addChild(resetBtn_, false);
    addChild(tapBtn_);
    addChild(tempoSlider_);
    addChild(bpmEditor_, false);

    bpmEditor_.setJustification(Font::kLeft);
    bpmEditor_.setBackgroundRounding(4.0f);
    bpmEditor_.setFont(makeFont(Weight::SemiBold, 18.0f));
    bpmEditor_.onEnterKey() += [this] { finishBpmEdit(true); };
    bpmEditor_.onEscapeKey() += [this] { finishBpmEdit(false); };

    slowerBtn_.onClick = [this] {
        if (onBeginTempoEdit) onBeginTempoEdit();
        if (onTempoChange) onTempoChange(std::clamp(bpm_ - 1, 20, 300));
        if (onEndTempoEdit) onEndTempoEdit();
    };
    quickerBtn_.onClick = [this] {
        if (onBeginTempoEdit) onBeginTempoEdit();
        if (onTempoChange) onTempoChange(std::clamp(bpm_ + 1, 20, 300));
        if (onEndTempoEdit) onEndTempoEdit();
    };
    resetBtn_.onClick = [this] {
        if (onResetTempo)
            onResetTempo();
    };
    tapBtn_.onClick = [this] {
        if (onTap)
            onTap();
    };
    tempoSlider_.onBeginEdit = [this] {
        if (onBeginTempoEdit)
            onBeginTempoEdit();
    };
    tempoSlider_.onChange = [this](float v) {
        if (onTempoChange)
            onTempoChange(std::clamp(static_cast<int>(std::lround(v)), 20, 300));
    };
    tempoSlider_.onEndEdit = [this] {
        if (onEndTempoEdit)
            onEndTempoEdit();
    };
}

void NowPanel::setScale(float scale)
{
    scale_ = scale;
    slowerBtn_.setScale(scale);
    quickerBtn_.setScale(scale);
    resetBtn_.setScale(scale);
    tapBtn_.setScale(scale);
    tempoSlider_.setScale(scale);
    bpmEditor_.setFont(makeFont(Weight::SemiBold, 18.0f * scale));
    resized();
    redraw();
}

void NowPanel::setBeat(const std::shared_ptr<const plugin::BeatInfo>& info, const plugin::BeatStatus& status)
{
    const std::string newTitle = info ? formatBeatTitle(info->name) : std::string();
    const std::string newNext = (status.hasPending && !status.pendingName.empty())
        ? ("Next: " + formatBeatTitle(status.pendingName))
        : std::string();
    const int own = info ? static_cast<int>(std::lround(info->bpm)) : 120;

    bool changed = (newTitle != beatTitle_ || newNext != nextBeatText_ || own != beatOwnBpm_);
    if (!changed && info)
        changed = (info->parts.size() != parts_.size());

    if (!changed && info) {
        for (size_t i = 0; i < parts_.size(); ++i) {
            if (parts_[i].name != info->parts[i].name) {
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        beatTitle_ = newTitle;
        nextBeatText_ = newNext;
        beatOwnBpm_ = own;
        parts_ = info ? info->parts : std::vector<plugin::PartInfo> {};
        resized();
        redraw();
    }
}

void NowPanel::setPlayback(const plugin::PlaybackState& state, int comingPartIndex, bool tempoSynced)
{
    const int newBpm = std::clamp(static_cast<int>(std::lround(state.effectiveTempo)), 20, 300);
    const bool showReset = state.tempoCustomized && !tempoSynced;
    if (newBpm != bpm_ || state.partIndex != currentPart_ || comingPartIndex != comingPart_
        || state.tempoCustomized != tempoCustomized_ || tempoSynced != tempoSynced_) {
        bpm_ = newBpm;
        currentPart_ = state.partIndex;
        comingPart_ = comingPartIndex;
        tempoCustomized_ = state.tempoCustomized;
        tempoSynced_ = tempoSynced;
        tempoSlider_.setValue(static_cast<float>(bpm_));
        tempoSlider_.setEnabled(!tempoSynced_);
        resetBtn_.setVisible(showReset);
        redraw();
    }
}

void NowPanel::setTapPressedVisual(bool pressed)
{
    tapBtn_.setPressedVisual(pressed);
}

void NowPanel::beginBpmEdit()
{
    if (tempoSynced_)
        return;

    editingBpm_ = true;
    bpmEditor_.setText(std::to_string(bpm_));
    bpmEditor_.setVisible(true);
    bpmEditor_.requestKeyboardFocus();
    bpmEditor_.selectAll();
    redraw();
}

void NowPanel::finishBpmEdit(bool commit)
{
    if (!editingBpm_)
        return;

    editingBpm_ = false;
    const std::string text = bpmEditor_.text().toUtf8();
    bpmEditor_.setVisible(false);
    if (commit) {
        char* end = nullptr;
        const long parsed = std::strtol(text.c_str(), &end, 10);
        if (end != text.c_str() && parsed > 0) {
            if (onBeginTempoEdit) onBeginTempoEdit();
            if (onTempoChange) onTempoChange(std::clamp(static_cast<int>(parsed), 20, 300));
            if (onEndTempoEdit) onEndTempoEdit();
        }
    }
    if (parent())
        parent()->requestKeyboardFocus();

    redraw();
}

void NowPanel::resized()
{
    const float w = width();
    const float h = height();
    const float partRowH = 28.0f * scale_;
    const float partsH = parts_.empty() ? 0.0f : static_cast<float>(parts_.size()) * partRowH + 8.0f * scale_;
    const float sliderH = 28.0f * scale_;
    const float bpmRowH = 38.0f * scale_;
    const float tempoY = std::max(0.0f, h - partsH - sliderH - bpmRowH - 18.0f * scale_);

    // BPM box on left, Reset in middle, Tap on right
    const float stepW = 32.0f * scale_;
    const float numW = 54.0f * scale_;
    const float bpmBoxW = stepW + 18.0f * scale_ + numW + stepW;
    slowerBtn_.setBounds(0.0f, tempoY, stepW, bpmRowH);
    bpmClickArea_ = visage::Bounds(stepW + 12.0f * scale_, tempoY + 2.0f * scale_, numW + 6.0f * scale_, bpmRowH - 4.0f * scale_);
    bpmEditor_.setBounds(bpmClickArea_.x(), bpmClickArea_.y(), bpmClickArea_.width(), bpmClickArea_.height());
    quickerBtn_.setBounds(bpmBoxW - stepW, tempoY, stepW, bpmRowH);

    const float resetSize = 32.0f * scale_;
    resetBtn_.setBounds(bpmBoxW + 6.0f * scale_, tempoY + (bpmRowH - resetSize) * 0.5f, resetSize, resetSize);

    const float tapW = std::min(78.0f * scale_, std::max(60.0f * scale_, w - bpmBoxW - resetSize - 10.0f * scale_));
    tapBtn_.setBounds(w - tapW, tempoY, tapW, bpmRowH);
    tempoSlider_.setBounds(0.0f, tempoY + bpmRowH + 4.0f * scale_, w, sliderH);
}

void NowPanel::mouseDown(const visage::MouseEvent& event)
{
    if (event.isLeftButton() && !tempoSynced_
        && bpmClickArea_.contains(event.position.x, event.position.y)) {
        beginBpmEdit();
    } else if (editingBpm_) {
        finishBpmEdit(true);
    }
}

void NowPanel::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    const float partRowH = 28.0f * scale_;
    const float partsH = parts_.empty() ? 0.0f : static_cast<float>(parts_.size()) * partRowH + 8.0f * scale_;
    const float sliderH = 28.0f * scale_;
    const float bpmRowH = 38.0f * scale_;
    const float tempoY = std::max(0.0f, h - partsH - sliderH - bpmRowH - 18.0f * scale_);

    // Beat title + optional "Next: <beat>" positioned directly above tempo block
    float titleBottom = tempoY - 14.0f * scale_;
    if (!nextBeatText_.empty()) {
        const Font nf = makeFont(Weight::SemiBold, 14.0f * scale_, canvas.dpiScale());
        canvas.setColor(theme::kCymbals);
        canvas.text(elideText(nextBeatText_, nf, w), nf, Font::kLeft, 0.0f, titleBottom - 20.0f * scale_, w, 20.0f * scale_);
        titleBottom -= 24.0f * scale_;
    }

    const Font tf = makeFont(Weight::SemiBold, 24.0f * scale_, canvas.dpiScale());
    const auto lines = wrapText(beatTitle_, tf, w);
    const float lineH = 30.0f * scale_;
    float ty = titleBottom - static_cast<float>(lines.size()) * lineH;
    canvas.setColor(theme::kText);
    for (const auto& line : lines) {
        canvas.text(line, tf, Font::kLeft, 0.0f, ty, w, lineH);
        ty += lineH;
    }

    // BPM bordered box
    const float stepW = 32.0f * scale_;
    const float numW = 54.0f * scale_;
    const float bpmBoxW = stepW + 18.0f * scale_ + numW + stepW;
    paintOutlineBox(canvas, 0.0f, tempoY, bpmBoxW, bpmRowH, 8.0f * scale_, 0x00000000u, theme::kEdge, 1.0f * scale_);

    // Quarter-note glyph
    const float qx = stepW + 5.0f * scale_;
    const float qy = tempoY + bpmRowH * 0.5f;
    canvas.setColor(theme::kSoft);
    canvas.circle(qx - 3.5f * scale_, qy + 3.0f * scale_, 7.0f * scale_);
    canvas.segment(qx + 2.8f * scale_, qy + 5.5f * scale_, qx + 2.8f * scale_, qy - 8.5f * scale_, 1.5f * scale_, true);

    if (!editingBpm_) {
        const Font bf = makeFont(Weight::SemiBold, 18.0f * scale_, canvas.dpiScale());
        canvas.setColor(tempoSynced_ ? theme::kSoft : theme::kText);
        canvas.text(std::to_string(bpm_), bf, Font::kLeft,
            bpmClickArea_.x() + 2.0f * scale_, tempoY, numW, bpmRowH);
    }

    // Parts list at bottom
    float py = h - partsH + 8.0f * scale_;
    const Font pf = makeFont(Weight::Regular, 15.0f * scale_, canvas.dpiScale());
    const Font pfb = makeFont(Weight::SemiBold, 15.0f * scale_, canvas.dpiScale());
    for (size_t i = 0; i < parts_.size(); ++i) {
        const bool isCurrent = (static_cast<int>(i) == currentPart_);
        const bool isComing = (static_cast<int>(i) == comingPart_);
        if (isCurrent)
            paintOutlineBox(canvas, 0.0f, py, w, partRowH - 2.0f * scale_, 6.0f * scale_, theme::kRaised, 0u, 0.0f);

        if (isComing)
            paintOutlineBox(canvas, 0.0f, py, w, partRowH - 2.0f * scale_, 6.0f * scale_, 0u, theme::kCymbals, 1.5f * scale_);

        canvas.setColor((isCurrent || isComing) ? theme::kText : theme::kSoft);
        const Font& f = isCurrent ? pfb : pf;
        canvas.text(elideText(parts_[i].name, f, w - 20.0f * scale_), f, Font::kLeft,
            10.0f * scale_, py, w - 20.0f * scale_, partRowH - 2.0f * scale_);
        py += partRowH;
    }
}

} // namespace batteur::ui
