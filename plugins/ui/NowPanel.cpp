#include "NowPanel.h"
#include "GestureLogic.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace batteur::ui {

using visage::Canvas;
using visage::Font;

namespace {
    // The quarter note before the tempo, and the space after it
    constexpr float kNoteW = 7.0f;
    constexpr float kNoteGap = 6.0f;
    constexpr float kBpmFontSize = 18.0f;
    constexpr float kBpmEditorMargin = 2.0f;
    constexpr float kFeelWordW = 54.0f;
    constexpr float kFeelSliderH = 22.0f;
    constexpr float kFeelWordH = 17.0f;
    constexpr float kFeelGap = 7.0f;
} // namespace

NowPanel::NowPanel()
    : slowerBtn_("\u2212")
    , quickerBtn_("+")
    , tapBtn_("Tap", "T")
    , resetFeelBtn_("Reset")
{
    slowerBtn_.setBordered(false);
    slowerBtn_.setFontSize(18.0f);
    slowerBtn_.setTextColor(theme::kSoft);
    quickerBtn_.setBordered(false);
    quickerBtn_.setFontSize(18.0f);
    quickerBtn_.setTextColor(theme::kSoft);
    resetBtn_.setBordered(false);
    resetBtn_.setTextColor(theme::kSoft);

    addChild(slowerBtn_);
    addChild(quickerBtn_);
    addChild(resetBtn_, false);
    addChild(tapBtn_);
    addChild(bpmEditor_, false);
    resetFeelBtn_.setBordered(false);
    resetFeelBtn_.setTextColor(theme::kSoft);
    addChild(resetFeelBtn_, false);
    for (auto& control : feel_) {
        addChild(control.slider);
        control.slider.setCentered(true);
        control.slider.setValue(0.0f);
        const auto param = control.param;
        control.slider.onBeginEdit = [this, param] { onBeginFeelEdit(param); };
        control.slider.onChange = [this, &control](float value) {
            if (value != control.last) {
                change_ = value - control.last;
                control.last = value;
                moving_ = &control;
                hintEnd_ = 0.0; // Until the pointer is released
            }
            onFeelChange(control.param, value);
            redraw(); // The words
        };
        control.slider.onEndEdit = [this, param] {
            moving_ = nullptr;
            onEndFeelEdit(param);
        };
    }
    resetFeelBtn_.onClick = [this] { resetFeel(); };

    bpmEditor_.setJustification(Font::kLeft);
    bpmEditor_.setBackgroundRounding(4.0f);
    bpmEditor_.setFont(makeFont(Weight::SemiBold, kBpmFontSize));
    bpmEditor_.onEnterKey() += [this] { finishBpmEdit(true); };
    bpmEditor_.onEscapeKey() += [this] { finishBpmEdit(false); };

    slowerBtn_.onClick = [this] {
        if (tempoSynced_)
            return;

        if (onBeginTempoEdit) onBeginTempoEdit();
        if (onTempoChange) onTempoChange(std::clamp(bpm_ - 1, 20, 300));
        if (onEndTempoEdit) onEndTempoEdit();
    };
    quickerBtn_.onClick = [this] {
        if (tempoSynced_)
            return;

        if (onBeginTempoEdit) onBeginTempoEdit();
        if (onTempoChange) onTempoChange(std::clamp(bpm_ + 1, 20, 300));
        if (onEndTempoEdit) onEndTempoEdit();
    };
    resetBtn_.onClick = [this] {
        if (onResetTempo)
            onResetTempo();
    };
    tapBtn_.onClick = [this] {
        if (tempoSynced_)
            return;

        if (onTap)
            onTap();
    };
}

void NowPanel::setScale(float scale)
{
    scale_ = scale;
    slowerBtn_.setScale(scale);
    quickerBtn_.setScale(scale);
    resetBtn_.setScale(scale);
    tapBtn_.setScale(scale);
    resetFeelBtn_.setScale(scale);
    for (auto& control : feel_)
        control.slider.setScale(scale);

    bpmEditor_.setFont(makeFont(Weight::SemiBold, kBpmFontSize * scale));
    bpmEditor_.setMargin(kBpmEditorMargin * scale, 0.0f);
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

void NowPanel::setPlayback(const plugin::PlaybackState& state, int comingPartIndex, bool tempoSynced, int comingHoldTier)
{
    if (tempoSynced && scrubber_.active) {
        if (scrubber_.end() && onEndTempoEdit)
            onEndTempoEdit();

        setCursorStyle(visage::MouseCursor::Arrow);
    }
    if (tempoSynced && editingBpm_)
        finishBpmEdit(false);

    const int newBpm = scrubber_.dragging
        ? bpm_
        : std::clamp(static_cast<int>(std::lround(state.effectiveTempo)), 20, 300);
    const bool showReset = state.tempoCustomized && !tempoSynced;
    if (newBpm != bpm_ || state.partIndex != currentPart_ || comingPartIndex != comingPart_
        || comingHoldTier != comingTier_
        || state.tempoCustomized != tempoCustomized_ || tempoSynced != tempoSynced_) {
        bpm_ = newBpm;
        currentPart_ = state.partIndex;
        comingPart_ = comingPartIndex;
        comingTier_ = comingHoldTier;
        tempoCustomized_ = state.tempoCustomized;
        tempoSynced_ = tempoSynced;
        const bool editable = !tempoSynced_;
        slowerBtn_.setEnabled(editable);
        quickerBtn_.setEnabled(editable);
        tapBtn_.setEnabled(editable);
        resetBtn_.setVisible(showReset);
        redraw();
    }
}

void NowPanel::setFeel(const plugin::EditorHost& host, double now)
{
    bool changed = false;
    for (auto& control : feel_) {
        const float value = host.paramValue(control.param);
        if (value != control.slider.value()) {
            control.slider.setValue(value);
            if (isFeelKnown_) {
                // From a pedal or the host: without a pointer, what it does stays on the dial for a moment
                moving_ = &control;
                change_ = value - control.last;
                hintEnd_ = now + kHintDuration;
            }
            control.last = value;
            redraw();
        }
        changed = changed || value != 0.0f;
    }
    isFeelKnown_ = true;
    if (hintEnd_ > 0.0 && now >= hintEnd_) {
        moving_ = nullptr;
        hintEnd_ = 0.0;
    }
    resetFeelBtn_.setVisible(changed);
}

void NowPanel::resetFeel()
{
    for (auto& control : feel_) {
        if (control.slider.value() == 0.0f)
            continue;

        onBeginFeelEdit(control.param);
        control.slider.setValue(0.0f);
        control.last = 0.0f;
        onFeelChange(control.param, 0.0f);
        onEndFeelEdit(control.param);
    }
}

const char* NowPanel::hint(plugin::Status status) const
{
    return moving_ ? feelHint(moving_->param, moving_->last, change_, status) : "";
}

void NowPanel::setTapPressedVisual(bool pressed)
{
    tapBtn_.setPressedVisual(pressed);
}

void NowPanel::beginBpmEdit()
{
    if (tempoSynced_)
        return;

    const Layout l = computeLayout();
    const float editorX = bpmTextX(l) - kBpmEditorMargin * scale_;
    bpmEditor_.setBounds(editorX, l.tempoY + 4.0f * scale_, l.bpmBoxW - l.stepW - editorX, l.bpmRowH - 8.0f * scale_);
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
            const int clamped = static_cast<int>(plugin::clampTempo(parsed));
            bpm_ = clamped;
            if (onBeginTempoEdit) onBeginTempoEdit();
            if (onTempoChange) onTempoChange(clamped);
            if (onEndTempoEdit) onEndTempoEdit();
        }
    }
    if (parent())
        parent()->requestKeyboardFocus();

    redraw();
}

void NowPanel::updateCursor(float x, float y)
{
    if (tempoSynced_) {
        setCursorStyle(visage::MouseCursor::Arrow);
        return;
    }

    if (scrubber_.dragging)
        setCursorStyle(visage::MouseCursor::Dragging);
    else if (bpmClickArea_.contains(x, y))
        setCursorStyle(visage::MouseCursor::Drag);
    else
        setCursorStyle(visage::MouseCursor::Arrow);
}

NowPanel::Layout NowPanel::computeLayout() const
{
    Layout l;
    l.w = width();
    l.h = height();
    l.partRowH = 28.0f * scale_;
    l.partsH = parts_.empty() ? 0.0f : static_cast<float>(parts_.size()) * l.partRowH + 16.0f * scale_;
    l.bpmRowH = 38.0f * scale_;
    l.tempoY = std::max(0.0f, l.h - l.partsH - l.bpmRowH);
    l.stepW = 28.0f * scale_;
    l.resetSize = 28.0f * scale_;

    // The tempo and the tap button share the row, which cannot fit the key of the latter when it is narrow
    const float minBoxW = 108.0f * scale_;
    const float maxBoxW = 136.0f * scale_;
    const float resetW = l.resetSize + 8.0f * scale_;
    l.tapW = tapBtn_.preferredWidth(true);
    l.showTapKey = (l.w - l.tapW - resetW >= minBoxW);
    if (!l.showTapKey)
        l.tapW = tapBtn_.preferredWidth(false);

    l.bpmBoxW = std::clamp(l.w - l.tapW - resetW, minBoxW, maxBoxW);

    // The title keeps the room of its button, so that it does not move when the feel changes
    const Font titleFont = makeFont(Weight::SemiBold, 24.0f * scale_, dpiScale());
    l.titleRowH = 30.0f * scale_;
    l.titleW = l.w - 8.0f * scale_ - resetFeelBtn_.preferredWidth();
    l.titleLines = wrapText(beatTitle_, titleFont, l.titleW);
    // The name of the next beat has its room above the title, also without one, so that nothing moves
    const float nextH = 24.0f * scale_;
    // Smaller windows have less room for the sliders, then for a long title
    const float feelBottom = l.tempoY - 8.0f * scale_;
    const auto feelRoom = [&] {
        return (feelBottom - nextH - 6.0f * scale_ - static_cast<float>(l.titleLines.size()) * l.titleRowH) / 3.0f;
    };
    const float smallestRowH = 20.0f * scale_;
    if (l.titleLines.size() > 1 && feelRoom() < smallestRowH)
        l.titleLines = { elideText(beatTitle_, titleFont, l.titleW) };

    const float stackedRowH = (kFeelSliderH + kFeelWordH + kFeelGap) * scale_;
    l.wordsBelow = feelRoom() >= stackedRowH;
    l.feelRowH = l.wordsBelow ? stackedRowH : std::clamp(feelRoom(), smallestRowH, 32.0f * scale_);
    l.feelY = feelBottom - 3.0f * l.feelRowH;
    l.titleY = l.feelY - 6.0f * scale_ - l.titleRowH;
    return l;
}

float NowPanel::bpmTextX(const Layout& l) const
{
    // The note and the number are centered together
    const float noteW = (kNoteW + kNoteGap) * scale_;
    const float textW = textWidth(std::to_string(bpm_), makeFont(Weight::SemiBold, kBpmFontSize * scale_, dpiScale()));
    return (l.bpmBoxW - noteW - textW) * 0.5f + noteW;
}

void NowPanel::resized()
{
    const Layout l = computeLayout();
    slowerBtn_.setBounds(0.0f, l.tempoY, l.stepW, l.bpmRowH);
    bpmClickArea_ = visage::Bounds(l.stepW, l.tempoY, l.bpmBoxW - 2.0f * l.stepW, l.bpmRowH);
    finishBpmEdit(false);
    quickerBtn_.setBounds(l.bpmBoxW - l.stepW, l.tempoY, l.stepW, l.bpmRowH);

    resetBtn_.setBounds(l.bpmBoxW + 4.0f * scale_, l.tempoY + (l.bpmRowH - l.resetSize) * 0.5f, l.resetSize, l.resetSize);

    tapBtn_.setKeyCap(l.showTapKey ? "T" : "");
    tapBtn_.setBounds(l.w - l.tapW, l.tempoY, l.tapW, l.bpmRowH);

    const float resetFeelW = resetFeelBtn_.preferredWidth();
    resetFeelBtn_.setBounds(l.w - resetFeelW, l.titleY, resetFeelW, l.titleRowH);

    const float wordW = l.wordsBelow ? 0.0f : kFeelWordW * scale_;
    const float sliderH = l.wordsBelow ? kFeelSliderH * scale_ : l.feelRowH;
    for (size_t i = 0; i < feel_.size(); ++i)
        feel_[i].slider.setBounds(wordW, l.feelY + static_cast<float>(i) * l.feelRowH, l.w - 2.0f * wordW, sliderH);
}

void NowPanel::mouseMove(const visage::MouseEvent& event)
{
    updateCursor(event.position.x, event.position.y);
}

void NowPanel::mouseExit(const visage::MouseEvent&)
{
    if (!scrubber_.dragging)
        setCursorStyle(visage::MouseCursor::Arrow);
}

void NowPanel::mouseDown(const visage::MouseEvent& event)
{
    if (event.isLeftButton() && !tempoSynced_
        && bpmClickArea_.contains(event.position.x, event.position.y)) {
        if (editingBpm_)
            finishBpmEdit(true);

        scrubber_.begin(event.position.x, event.position.y, bpm_, scale_);
    } else if (editingBpm_) {
        finishBpmEdit(true);
    }
}

void NowPanel::mouseDrag(const visage::MouseEvent& event)
{
    if (!scrubber_.active)
        return;

    const bool wasDragging = scrubber_.dragging;
    const auto nextBpm = scrubber_.move(event.position.x, event.position.y);
    if (!nextBpm)
        return;

    bool changed = false;
    if (!wasDragging) {
        updateCursor(event.position.x, event.position.y);
        if (onBeginTempoEdit)
            onBeginTempoEdit();

        changed = true;
    }
    if (*nextBpm != bpm_) {
        bpm_ = *nextBpm;
        if (onTempoChange)
            onTempoChange(bpm_);

        changed = true;
    }
    if (changed)
        redraw();
}

void NowPanel::mouseUp(const visage::MouseEvent& event)
{
    if (!scrubber_.active)
        return;

    if (!event.isCancelled() && !event.isLeftButton())
        return;

    const bool wasDragging = scrubber_.end();
    if (event.isCancelled())
        setCursorStyle(visage::MouseCursor::Arrow);
    else
        updateCursor(event.position.x, event.position.y);

    if (wasDragging) {
        if (onEndTempoEdit)
            onEndTempoEdit();

        redraw();
    } else if (!event.isCancelled()) {
        beginBpmEdit();
    }
}

void NowPanel::draw(Canvas& canvas)
{
    const Layout l = computeLayout();

    // Optional "Next: <beat>" and beat title, above the sliders
    if (!nextBeatText_.empty()) {
        const Font nf = makeFont(Weight::SemiBold, 14.0f * scale_, canvas.dpiScale());
        canvas.setColor(theme::kCymbals);
        canvas.text(elideText(nextBeatText_, nf, l.w), nf, Font::kLeft, 0.0f,
            l.titleY - static_cast<float>(l.titleLines.size() - 1) * l.titleRowH - 22.0f * scale_, l.w, 20.0f * scale_);
    }

    const Font tf = makeFont(Weight::SemiBold, 24.0f * scale_, canvas.dpiScale());
    canvas.setColor(theme::kText);
    for (size_t i = 0; i < l.titleLines.size(); ++i) {
        const float y = l.titleY - static_cast<float>(l.titleLines.size() - 1 - i) * l.titleRowH;
        canvas.text(l.titleLines[i], tf, Font::kLeft, 0.0f, y, l.w, l.titleRowH);
    }

    const Font regular = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
    const Font bold = makeFont(Weight::SemiBold, 14.0f * scale_, canvas.dpiScale());
    const float wordH = l.wordsBelow ? kFeelWordH * scale_ : l.feelRowH;
    for (size_t i = 0; i < feel_.size(); ++i) {
        const float y = l.feelY + static_cast<float>(i) * l.feelRowH + (l.wordsBelow ? kFeelSliderH * scale_ : 0.0f);
        const float value = feel_[i].slider.value();
        canvas.setColor(value < 0.0f ? theme::kText : theme::kSoft);
        canvas.text(feel_[i].low, value < 0.0f ? bold : regular, Font::kLeft, 0.0f, y, l.w, wordH);
        canvas.setColor(value > 0.0f ? theme::kText : theme::kSoft);
        canvas.text(feel_[i].high, value > 0.0f ? bold : regular, Font::kRight, 0.0f, y, l.w, wordH);
    }

    // BPM bordered box (full pill including - and + shades while scrubbing)
    const uint32_t boxBg = scrubber_.dragging ? theme::kRaised : 0x00000000u;
    const uint32_t boxBorder = scrubber_.dragging ? theme::kCymbals : theme::kEdge;
    paintOutlineBox(canvas, 0.0f, l.tempoY, l.bpmBoxW, l.bpmRowH, 8.0f * scale_, boxBg, boxBorder, 1.0f * scale_);

    // Quarter-note glyph
    const float textX = editingBpm_ ? bpmEditor_.x() + kBpmEditorMargin * scale_ : bpmTextX(l);
    const float qx = textX - (kNoteW * 0.5f + kNoteGap) * scale_;
    const float qy = l.tempoY + l.bpmRowH * 0.5f;
    canvas.setColor(theme::kSoft);
    canvas.circle(qx - 3.5f * scale_, qy + 2.25f * scale_, 7.0f * scale_);
    canvas.segment(qx + 2.8f * scale_, qy + 4.75f * scale_, qx + 2.8f * scale_, qy - 9.25f * scale_, 1.5f * scale_, true);

    if (!editingBpm_) {
        const Font bf = makeFont(Weight::SemiBold, kBpmFontSize * scale_, canvas.dpiScale());
        canvas.setColor(tempoSynced_ ? theme::kSoft : theme::kText);
        canvas.text(std::to_string(bpm_), bf, Font::kLeft,
            textX, l.tempoY, l.bpmBoxW - l.stepW - textX, l.bpmRowH);
    }

    // Parts list at bottom
    float py = l.h - static_cast<float>(parts_.size()) * l.partRowH;
    const Font pf = makeFont(Weight::Regular, 15.0f * scale_, canvas.dpiScale());
    const Font pfb = makeFont(Weight::SemiBold, 15.0f * scale_, canvas.dpiScale());
    for (size_t i = 0; i < parts_.size(); ++i) {
        const bool isCurrent = (static_cast<int>(i) == currentPart_);
        const bool isComing = (static_cast<int>(i) == comingPart_);
        if (isCurrent)
            paintOutlineBox(canvas, 0.0f, py, l.w, l.partRowH - 2.0f * scale_, 6.0f * scale_, theme::kRaised, 0u, 0.0f);

        if (isComing)
            paintOutlineBox(canvas, 0.0f, py, l.w, l.partRowH - 2.0f * scale_, 6.0f * scale_, 0u, theme::holdTierColor(comingTier_), 1.5f * scale_);

        canvas.setColor((isCurrent || isComing) ? theme::kText : theme::kSoft);
        const Font& f = isCurrent ? pfb : pf;
        canvas.text(elideText(parts_[i].name, f, l.w - 20.0f * scale_), f, Font::kLeft,
            10.0f * scale_, py, l.w - 20.0f * scale_, l.partRowH - 2.0f * scale_);
        py += l.partRowH;
    }
}

} // namespace batteur::ui
