#include "Dial.h"
#include <algorithm>
#include <cmath>

namespace batteur::ui {

using visage::Canvas;
using visage::Font;

namespace {
    constexpr float kStopW = 104.0f;
    constexpr float kStopH = 38.0f;
    constexpr float kStopGap = 8.0f;
} // namespace

DialFrame::DialFrame()
    : stopButton_("Stop", "Esc")
{
    addChild(stopButton_, false);
    stopButton_.onClick = [this] {
        if (onStop)
            onStop();
    };
}

void DialFrame::setScale(float scale)
{
    scale_ = scale;
    stopButton_.setScale(scale);
    resized();
    redraw();
}

void DialFrame::setBeat(int timeNum, int timeDenom, std::vector<DialMark> preview)
{
    model_.setBeat(timeNum, timeDenom, std::move(preview));
    redraw();
}

void DialFrame::setBarDuration(double seconds)
{
    model_.setBarDuration(seconds);
}

void DialFrame::setState(float position, bool playing, double nowSec)
{
    nowSec_ = nowSec;
    model_.setState(position, playing, nowSec);
    stopButton_.setVisible(playing);
    redraw();
}

void DialFrame::addHit(uint8_t note, float velocity, float barPosition, double nowSec)
{
    nowSec_ = nowSec;
    model_.addHit(note, velocity, barPosition, nowSec);
    redraw();
}

void DialFrame::setCenterText(std::string status, std::string subtext)
{
    if (statusText_ != status || subtext_ != subtext) {
        statusText_ = std::move(status);
        subtext_ = std::move(subtext);
        redraw();
    }
}

void DialFrame::tick(double nowSec)
{
    nowSec_ = nowSec;
    model_.pruneAndStep(nowSec);
    if (model_.shouldAnimate())
        redraw();
}

void DialFrame::resized()
{
    const float btnW = kStopW * scale_;
    const float btnH = kStopH * scale_;
    stopButton_.setBounds(std::round((width() - btnW) * 0.5f), std::round(height() - btnH), btnW, btnH);
}

void DialFrame::measureLabels(float R, float dpiScale)
{
    if (std::fabs(R - measuredR_) < 0.5f)
        return;

    measuredR_ = R;
    const float diam = R * 2.0f;
    labelFontSize_ = std::min(0.075f, std::max(0.055f, 18.0f * scale_ / std::max(1.0f, diam)));
    const Font f = makeFont(Weight::SemiBold, labelFontSize_ * R, dpiScale);

    for (size_t i = 0; i < kDialRings.size(); ++i) {
        const auto& ring = kDialRings[i];
        const std::string name = ring.name;
        letterWidths_[i].clear();
        const float start = labelStartAngle(ring.radius);
        float sum = start;
        for (char ch : name) {
            std::string s(1, ch);
            const float ang = (textWidth(s, f) / R) / ring.radius;
            letterWidths_[i].push_back(ang);
            sum += ang;
        }
        labelSpans_[i] = { start, sum };
    }
}

void DialFrame::drawHit(Canvas& canvas, float cx, float cy, float R,
    const DialMark& mark, float opacity, float flash)
{
    const int ringIdx = ringIndexForNote(mark.note);
    if (ringIdx < 0)
        return;

    const auto& ring = kDialRings[static_cast<size_t>(ringIdx)];
    const float place = mark.position / static_cast<float>(model_.beats()) * kTurn;
    const float angle = place - kTurn * 0.25f;
    const float rNorm = hitRadius(mark.velocity, flash);
    const float margin = rNorm / ring.radius;
    const float alpha = applyLabelCoverDim(
        opacity, model_.namesOpacity(), place, margin,
        labelSpans_[static_cast<size_t>(ringIdx)].start,
        labelSpans_[static_cast<size_t>(ringIdx)].end);

    const float px = cx + ring.radius * R * std::cos(angle);
    const float py = cy + ring.radius * R * std::sin(angle);
    const float d = rNorm * 2.0f * R;
    canvas.setColor(theme::withAlpha(ring.color, alpha));
    canvas.circle(px - d * 0.5f, py - d * 0.5f, d);
}

void DialFrame::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    // The stop button has its place under the dial, also when it is hidden so the dial does not move
    const float dialH = h - (kStopH + kStopGap) * scale_;
    const float side = std::min(w, dialH);
    if (side < 10.0f)
        return;

    const float R = side * 0.5f;
    const float cx = w * 0.5f;
    const float cy = std::min(h * 0.5f, dialH - R);
    measureLabels(R, canvas.dpiScale());

    // 5 concentric drum rings
    canvas.setColor(theme::kBand);
    const float ringThick = kRingWidth * R;
    for (const auto& ring : kDialRings) {
        const float outerD = (ring.radius + kRingWidth * 0.5f) * 2.0f * R;
        canvas.ring(cx - outerD * 0.5f, cy - outerD * 0.5f, outerD, ringThick);
    }

    // Beat & subdivision ticks
    const int beats = model_.beats();
    const int divisions = model_.divisions();
    const int totalTicks = beats * divisions;
    for (int t = 0; t < totalTicks; ++t) {
        const bool onBeat = (t % divisions == 0);
        const float a = static_cast<float>(t) / static_cast<float>(totalTicks) * kTurn;
        const float sx = std::sin(a);
        const float cs = -std::cos(a);
        const float r1 = (onBeat ? 0.86f : 0.865f) * R;
        const float r2 = (onBeat ? 0.915f : 0.895f) * R;
        canvas.setColor(onBeat ? theme::kText : theme::kEdge);
        canvas.segment(cx + r1 * sx, cy + r1 * cs, cx + r2 * sx, cy + r2 * cs,
            (onBeat ? 0.012f : 0.006f) * R, false);
    }

    // Beat numbers around the rim
    const Font numFont = makeFont(Weight::SemiBold, 0.06f * R, canvas.dpiScale());
    canvas.setColor(theme::kSoft);
    const float numBox = 0.12f * R;
    for (int b = 0; b < beats; ++b) {
        const float a = static_cast<float>(b) / static_cast<float>(beats) * kTurn;
        const float tx = cx + 0.96f * R * std::sin(a);
        const float ty = cy - 0.96f * R * std::cos(a);
        canvas.text(std::to_string(b + 1), numFont, Font::kCenter,
            tx - numBox * 0.5f, ty - numBox * 0.5f, numBox, numBox);
    }

    // Sweeping hand trail (segmented radial band approximation of conic gradient)
    const float handAngle = model_.interpolatedAngle(nowSec_);
    if (model_.playing()) {
        constexpr int kSteps = 24;
        const float bandThickness = (kDialOuter - kDialInner) * R;
        const float bandOuterD = kDialOuter * 2.0f * R;
        const float sliceSpan = (kTrailFraction * kTurn) / static_cast<float>(kSteps);
        for (int s = 0; s < kSteps; ++s) {
            const float t = (static_cast<float>(s) + 0.5f) / static_cast<float>(kSteps);
            const float alpha = 0.25f * t;
            // Canvas::arc: check 0 = +X clockwise or top; use segment wedges around the band for guaranteed angle match.
            const float a0 = handAngle - kTrailFraction * kTurn * (1.0f - static_cast<float>(s) / static_cast<float>(kSteps)) - kTurn * 0.25f;
            const float a1 = a0 + sliceSpan + 0.004f;
            const float midR = (kDialInner + kDialOuter) * 0.5f * R;
            const float x0 = cx + midR * std::cos(a0);
            const float y0 = cy + midR * std::sin(a0);
            const float x1 = cx + midR * std::cos(a1);
            const float y1 = cy + midR * std::sin(a1);
            (void)bandOuterD;
            canvas.setColor(theme::withAlpha(0xffffffffu, alpha));
            canvas.segment(x0, y0, x1, y1, bandThickness, false);
        }
    }

    // Hit marks (live when playing or fading, preview when stopped)
    if (model_.playing() || !model_.marks().empty()) {
        for (const auto& mark : model_.marks()) {
            const double age = nowSec_ - mark.timeSec;
            const float opacity = hitOpacity(age, model_.barDuration());
            const float flash = hitFlash(age);
            drawHit(canvas, cx, cy, R, mark, opacity, flash);
        }
    } else {
        for (const auto& hit : model_.preview())
            drawHit(canvas, cx, cy, R, hit, 0.6f, 0.0f);
    }

    // Ring labels fading out while playing
    if (model_.namesOpacity() > 0.005f) {
        const Font labelFont = makeFont(Weight::SemiBold, labelFontSize_ * R, canvas.dpiScale());
        const float charBox = labelFontSize_ * R * 1.4f;
        for (size_t i = 0; i < kDialRings.size(); ++i) {
            const auto& ring = kDialRings[i];
            float pos = labelSpans_[i].start;
            canvas.setColor(theme::withAlpha(ring.color, model_.namesOpacity()));
            const std::string name = ring.name;
            for (size_t c = 0; c < name.size() && c < letterWidths_[i].size(); ++c) {
                const float ang = letterWidths_[i][c];
                const float a = pos + ang * 0.5f;
                const float lx = cx + ring.radius * R * std::sin(a);
                const float ly = cy - ring.radius * R * std::cos(a);
                canvas.text(std::string(1, name[c]), labelFont, Font::kCenter,
                    lx - charBox * 0.5f, ly - charBox * 0.5f, charBox, charBox);
                pos += ang;
            }
        }
    }

    // Sweeping hand
    if (model_.playing()) {
        const float sx = std::sin(handAngle);
        const float cs = -std::cos(handAngle);
        canvas.setColor(theme::kText);
        canvas.segment(cx + kDialInner * R * sx, cy + kDialInner * R * cs,
            cx + kDialOuter * R * sx, cy + kDialOuter * R * cs,
            std::max(1.5f, 0.01f * R), false);
    }

    // Center status text + count
    const float statusSize = std::clamp(side * 0.055f, 17.0f * scale_, 28.0f * scale_);
    const Font statusFont = makeFont(Weight::SemiBold, statusSize, canvas.dpiScale());
    const float innerW = kDialInner * 2.0f * R - 12.0f * scale_;
    canvas.setColor(theme::kText);
    canvas.text(statusText_, statusFont, Font::kCenter,
        cx - innerW * 0.5f, cy - statusSize * 0.7f, innerW, statusSize * 1.4f);

    if (!subtext_.empty()) {
        const float subSize = std::clamp(side * 0.034f, 13.0f * scale_, 17.0f * scale_);
        const Font subFont = makeFont(Weight::Regular, subSize, canvas.dpiScale());
        canvas.setColor(theme::kSoft);
        canvas.text(subtext_, subFont, Font::kCenter,
            cx - innerW * 0.5f, cy + statusSize * 0.55f, innerW, subSize * 1.4f);
    }
}

} // namespace batteur::ui
