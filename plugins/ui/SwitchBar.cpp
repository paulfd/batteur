#include "SwitchBar.h"
#include "Theme.h"
#include "Widgets.h"
#include <algorithm>
#include <cmath>

namespace batteur::ui {

using visage::Canvas;
using visage::Font;

SwitchBar::SwitchBar()
{
    setCursorStyle(visage::MouseCursor::Pointing);
}

void SwitchBar::setScale(float scale)
{
    scale_ = scale;
    resized();
    redraw();
}

void SwitchBar::updateState(plugin::Status status, int partIndex,
    const std::vector<plugin::PartInfo>& parts,
    bool hasBreak, bool mainPressed, bool accentPressed, bool breakPressed,
    double heldSeconds, double effectiveBpm)
{
    const MainSwitchView newView = computeMainSwitchView(status, partIndex, parts, mainPressed, heldSeconds, effectiveBpm);
    const int newNumParts = static_cast<int>(parts.size());
    const bool breakChanged = (hasBreak != hasBreak_);
    const bool changed = breakChanged
        || (status != status_)
        || (newNumParts != numParts_)
        || (mainPressed != mainPressed_)
        || (accentPressed != accentPressed_)
        || (breakPressed != breakPressed_)
        || !(newView == mainView_);
    if (!changed)
        return;

    status_ = status;
    numParts_ = newNumParts;
    hasBreak_ = hasBreak;
    mainPressed_ = mainPressed;
    accentPressed_ = accentPressed;
    breakPressed_ = breakPressed;
    mainView_ = newView;
    if (breakChanged)
        resized();

    redraw();
}

void SwitchBar::resized()
{
    const float w = width();
    const float h = height();
    const float gap = 14.0f * scale_;
    if (hasBreak_) {
        const float totalRatio = 2.4f + 1.0f + 1.0f;
        const float avail = std::max(0.0f, w - 2.0f * gap);
        const float mainW = std::round(avail * (2.4f / totalRatio));
        const float secW = std::round(avail * (1.0f / totalRatio));
        mainBounds_ = visage::Bounds(0.0f, 0.0f, mainW, h);
        accentBounds_ = visage::Bounds(mainW + gap, 0.0f, secW, h);
        breakBounds_ = visage::Bounds(mainW + gap + secW + gap, 0.0f, std::max(0.0f, w - (mainW + secW + 2.0f * gap)), h);
    } else {
        const float avail = std::max(0.0f, w - gap);
        const float mainW = std::round(avail * (2.4f / 3.4f));
        mainBounds_ = visage::Bounds(0.0f, 0.0f, mainW, h);
        accentBounds_ = visage::Bounds(mainW + gap, 0.0f, std::max(0.0f, avail - mainW), h);
        breakBounds_ = visage::Bounds(0.0f, 0.0f, 0.0f, 0.0f);
    }
}

SwitchBar::Target SwitchBar::targetAt(float x, float y) const noexcept
{
    if (mainBounds_.contains(x, y))
        return Target::Main;

    if (accentBounds_.contains(x, y))
        return Target::Accent;

    if (hasBreak_ && breakBounds_.contains(x, y))
        return Target::Break;

    return Target::None;
}

void SwitchBar::mouseDown(const visage::MouseEvent& event)
{
    if (!event.isLeftButton())
        return;

    pointerTarget_ = targetAt(event.position.x, event.position.y);
    if (pointerTarget_ == Target::Main && onMain)
        onMain(true);
    else if (pointerTarget_ == Target::Accent && onAccent)
        onAccent(true);
    else if (pointerTarget_ == Target::Break && onBreak)
        onBreak(true);
}

void SwitchBar::mouseUp(const visage::MouseEvent&)
{
    const Target t = pointerTarget_;
    pointerTarget_ = Target::None;
    if (t == Target::Main && onMain)
        onMain(false);
    else if (t == Target::Accent && onAccent)
        onAccent(false);
    else if (t == Target::Break && onBreak)
        onBreak(false);
}

void SwitchBar::drawMain(Canvas& canvas, const visage::Bounds& b)
{
    const float r = 12.0f * scale_;
    const auto tierColor = [](int tier) noexcept -> uint32_t {
        return (tier % 2 == 1) ? theme::kCymbals : theme::kToms;
    };

    uint32_t bg = (mainPressed_ && !mainView_.canMove) ? theme::kMainPressed : theme::kText;
    if (mainView_.cancels)
        bg = theme::kMainPressed;
    else if (mainView_.moves)
        bg = tierColor(mainView_.holdTier);

    canvas.setColor(bg);
    canvas.roundedRectangle(b.x(), b.y(), b.width(), b.height(), r);

    // Stepped hold sweep across the switch: gold (+1), teal (+2), silver (approaching cancel)
    if (mainView_.holdSweep > 0.0f && !mainView_.cancels) {
        const int nextTier = mainView_.holdTier + 1;
        const bool sweepingToCancel = (numParts_ > 1 && nextTier >= numParts_);
        const uint32_t sweepColor = sweepingToCancel ? theme::kMainPressed : tierColor(nextTier);
        canvas.saveState();
        canvas.trimClampBounds(b.x(), b.y(), b.width() * mainView_.holdSweep, b.height());
        canvas.setColor(sweepColor);
        canvas.roundedRectangle(b.x(), b.y(), b.width(), b.height(), r);
        canvas.restoreState();
    }

    const float padX = 22.0f * scale_;
    const float padY = 14.0f * scale_;
    paintKeyCap(canvas, "Space", b.right() - padX, b.y() + padY, scale_, theme::kBack, 0.75f);

    if (!mainView_.playing || mainView_.moves || mainView_.cancels) {
        const Font lf = makeFont(Weight::SemiBold, 24.0f * scale_, canvas.dpiScale());
        const Font hf = makeFont(Weight::Regular, 15.0f * scale_, canvas.dpiScale());
        canvas.setColor(theme::kBack);
        const float textW = b.width() - padX * 2.0f - 62.0f * scale_;
        canvas.text(elideText(mainView_.label, lf, textW), lf, Font::kLeft,
            b.x() + padX, b.y() + padY, textW, 32.0f * scale_);
        if (!mainView_.hint.empty()) {
            canvas.text(elideText(mainView_.hint, hf, b.width() - padX * 2.0f), hf, Font::kLeft,
                b.x() + padX, b.bottom() - padY - 22.0f * scale_, b.width() - padX * 2.0f, 22.0f * scale_);
        }
        return;
    }

    // Playing: 2 or 3 gesture columns (Press Fill / Hold Next or Pick part / Press twice End)
    struct Item {
        const char* hint;
        const char* action;
        plugin::Status status;
    };
    std::vector<Item> items;
    items.push_back({ "Press", "Fill", plugin::Status::Fill });
    if (mainView_.showHoldLegend)
        items.push_back({ "Hold", mainView_.multiPartPick ? "Pick part" : "Next part", plugin::Status::Next });

    items.push_back({ "Press twice", "End", plugin::Status::Ending });

    const float availW = b.width() - padX * 2.0f - 62.0f * scale_;
    const float gap = 8.0f * scale_;
    const float colW = (availW - gap * static_cast<float>(items.size() - 1)) / static_cast<float>(items.size());
    const Font hintF = makeFont(Weight::Regular, 13.5f * scale_, canvas.dpiScale());
    const Font actF = makeFont(Weight::SemiBold, 19.0f * scale_, canvas.dpiScale());

    float x = b.x() + padX - 8.0f * scale_;
    const float boxY = b.y() + 10.0f * scale_;
    const float boxH = b.height() - 20.0f * scale_;
    for (const auto& item : items) {
        const bool rec = (status_ == item.status);
        if (rec) {
            canvas.setColor(theme::kBack);
            canvas.roundedRectangle(x, boxY, colW, boxH, 8.0f * scale_);
        }
        const uint32_t fg = rec ? theme::kText : theme::kBack;
        canvas.setColor(fg);
        canvas.text(item.hint, hintF, Font::kLeft, x + 10.0f * scale_, boxY + 8.0f * scale_, colW - 14.0f * scale_, 20.0f * scale_);
        canvas.text(item.action, actF, Font::kLeft, x + 10.0f * scale_, boxY + boxH - 32.0f * scale_, colW - 14.0f * scale_, 26.0f * scale_);
        x += colW + gap;
    }
}

void SwitchBar::drawSecondary(Canvas& canvas, const visage::Bounds& b,
    const std::string& label, const std::string& hint, const std::string& key, bool pressed)
{
    const uint32_t bg = pressed ? theme::kEdge : theme::kRaised;
    canvas.setColor(bg);
    canvas.roundedRectangle(b.x(), b.y(), b.width(), b.height(), 12.0f * scale_);

    const float padX = 20.0f * scale_;
    const float padY = 14.0f * scale_;
    paintKeyCap(canvas, key, b.right() - padX, b.y() + padY, scale_, theme::kText, 0.75f);

    const Font lf = makeFont(Weight::SemiBold, 23.0f * scale_, canvas.dpiScale());
    const Font hf = makeFont(Weight::Regular, 14.5f * scale_, canvas.dpiScale());
    canvas.setColor(theme::kText);
    canvas.text(label, lf, Font::kLeft, b.x() + padX, b.y() + padY, b.width() - padX * 2.0f - 28.0f * scale_, 32.0f * scale_);
    canvas.text(elideText(hint, hf, b.width() - padX * 2.0f), hf, Font::kLeft,
        b.x() + padX, b.bottom() - padY - 22.0f * scale_, b.width() - padX * 2.0f, 22.0f * scale_);
}

void SwitchBar::draw(Canvas& canvas)
{
    drawMain(canvas, mainBounds_);
    drawSecondary(canvas, accentBounds_, "Accent", "Play a crash on top", "A", accentPressed_);
    if (hasBreak_)
        drawSecondary(canvas, breakBounds_, "Break", "Play the break", "B", breakPressed_);
}

} // namespace batteur::ui
