#include "BeatBrowser.h"
#include <algorithm>
#include <cmath>

namespace batteur::ui {

using visage::Canvas;
using visage::Font;

BeatBrowser::BeatBrowser()
    : openBtn_("Open\u2026")
{
    openBtn_.setFontSize(12.0f);
    addChild(openBtn_);
    openBtn_.onClick = [this] {
        if (onOpenFile)
            onOpenFile();
    };
}

void BeatBrowser::setScale(float scale)
{
    scale_ = scale;
    openBtn_.setScale(scale);
    rebuildRows();
    resized();
    redraw();
}

void BeatBrowser::setBeats(const std::vector<plugin::BundledBeat>& beats)
{
    groups_ = groupBeatsByFamily(beats);
    rebuildRows();
    redraw();
}

void BeatBrowser::setStatus(const plugin::BeatStatus& status, bool playing)
{
    const std::string newActive = status.idOrPath;
    const std::string newPending = (status.hasPending && playing) ? status.pendingIdOrPath : std::string();
    if (newActive != activeId_ || newPending != pendingId_ || playing != playing_) {
        activeId_ = newActive;
        pendingId_ = newPending;
        playing_ = playing;
        redraw();
    }
}

void BeatBrowser::rebuildRows()
{
    rows_.clear();
    float y = 0.0f;
    const float headerH = 28.0f * scale_;
    const float itemH = 29.0f * scale_;
    const float gap = 12.0f * scale_;

    for (size_t g = 0; g < groups_.size(); ++g) {
        if (g > 0)
            y += gap;

        rows_.push_back({ true, groups_[g].family, {}, {}, y, headerH });
        y += headerH;
        for (const auto* beat : groups_[g].beats) {
            rows_.push_back({
                false,
                formatBeatTitle(beat->name),
                formatBeatDetails(beat->name, beat->timeNum, beat->timeDenom, beat->bpm),
                beat->id,
                y,
                itemH,
            });
            y += itemH;
        }
    }
    contentHeight_ = y;
    clampScroll();
}

void BeatBrowser::scrollToActive()
{
    const float listH = std::max(0.0f, height() - 36.0f * scale_);
    for (const auto& row : rows_) {
        if (!row.isHeader && row.id == activeId_) {
            scrollY_ = row.y - listH * 0.5f + row.h * 0.5f;
            clampScroll();
            redraw();
            break;
        }
    }
}

void BeatBrowser::clampScroll() noexcept
{
    const float listH = std::max(0.0f, height() - 36.0f * scale_);
    const float maxScroll = std::max(0.0f, contentHeight_ - listH);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScroll);
}

void BeatBrowser::resized()
{
    const float btnW = 64.0f * scale_;
    const float btnH = 26.0f * scale_;
    const float titleW = textWidth("Beats", makeFont(Weight::SemiBold, 17.0f * scale_));
    openBtn_.setBounds(8.0f * scale_ + titleW + 12.0f * scale_, 1.0f * scale_, btnW, btnH);
    clampScroll();
}

int BeatBrowser::hitTest(float, float y) const noexcept
{
    const float headerEnd = 36.0f * scale_;
    if (y < headerEnd)
        return -1;

    const float contentY = y - headerEnd + scrollY_;
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (!rows_[i].isHeader && contentY >= rows_[i].y && contentY < rows_[i].y + rows_[i].h)
            return static_cast<int>(i);
    }
    return -1;
}

void BeatBrowser::mouseMove(const visage::MouseEvent& event)
{
    const int idx = hitTest(event.position.x, event.position.y);
    if (idx != hoveredRow_) {
        hoveredRow_ = idx;
        setCursorStyle(idx >= 0 ? visage::MouseCursor::Pointing : visage::MouseCursor::Arrow);
        redraw();
    }
}

void BeatBrowser::mouseExit(const visage::MouseEvent&)
{
    if (hoveredRow_ != -1) {
        hoveredRow_ = -1;
        setCursorStyle(visage::MouseCursor::Arrow);
        redraw();
    }
}

void BeatBrowser::mouseDown(const visage::MouseEvent& event)
{
    if (!event.isLeftButton())
        return;

    const int idx = hitTest(event.position.x, event.position.y);
    if (idx >= 0 && static_cast<size_t>(idx) < rows_.size() && onSelectBeat)
        onSelectBeat(rows_[static_cast<size_t>(idx)].id);
}

bool BeatBrowser::mouseWheel(const visage::MouseEvent& event)
{
    scrollY_ -= event.wheel_delta_y * 28.0f * scale_;
    clampScroll();
    redraw();
    return true;
}

void BeatBrowser::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    const float headerEnd = 36.0f * scale_;
    const float listH = std::max(0.0f, h - headerEnd);
    const float scrollbarW = 6.0f * scale_;
    const float rowW = w - scrollbarW - 4.0f * scale_;

    // Sticky header
    const Font titleFont = makeFont(Weight::SemiBold, 17.0f * scale_, canvas.dpiScale());
    const Font unitFont = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
    canvas.setColor(theme::kText);
    canvas.text("Beats", titleFont, Font::kLeft, 8.0f * scale_, 0.0f, 70.0f * scale_, 28.0f * scale_);
    canvas.setColor(theme::kSoft);
    // On top of the tempos
    canvas.text("bpm", unitFont, Font::kRight, rowW - 48.0f * scale_, 0.0f, 40.0f * scale_, 28.0f * scale_);

    // Scrollable list
    canvas.saveState();
    canvas.trimClampBounds(0.0f, headerEnd, w, listH);

    const Font familyFont = makeFont(Weight::SemiBold, 13.5f * scale_, canvas.dpiScale());
    const Font itemFont = makeFont(Weight::Regular, 14.5f * scale_, canvas.dpiScale());
    const Font itemBold = makeFont(Weight::SemiBold, 14.5f * scale_, canvas.dpiScale());
    const Font detailFont = makeFont(Weight::Regular, 13.5f * scale_, canvas.dpiScale());

    for (size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = rows_[i];
        const float y = headerEnd + row.y - scrollY_;
        if (y + row.h < headerEnd || y > h)
            continue;

        if (row.isHeader) {
            canvas.setColor(theme::kSoft);
            canvas.text(elideText(row.title, familyFont, rowW - 12.0f * scale_), familyFont, Font::kLeft,
                8.0f * scale_, y, rowW - 12.0f * scale_, row.h);
            continue;
        }

        const bool isActive = (row.id == activeId_);
        const bool isPending = (row.id == pendingId_ && !isActive);
        const bool isHovered = (static_cast<int>(i) == hoveredRow_);

        if (isActive) {
            canvas.setColor(theme::kText);
            canvas.roundedRectangle(0.0f, y, rowW, row.h - 1.0f * scale_, 6.0f * scale_);
        } else if (isHovered) {
            canvas.setColor(theme::kBand);
            canvas.roundedRectangle(0.0f, y, rowW, row.h - 1.0f * scale_, 6.0f * scale_);
        }
        if (isPending) {
            canvas.setColor(theme::kCymbals);
            canvas.roundedRectangleBorder(0.0f, y, rowW, row.h - 1.0f * scale_, 6.0f * scale_, 1.2f * scale_);
        }

        const std::string rightText = isPending ? "Next" : row.details;
        const Font& rf = isPending ? itemBold : detailFont;
        const float rightW = textWidth(rightText, rf) + 6.0f * scale_;
        const float nameW = std::max(0.0f, rowW - 16.0f * scale_ - rightW - 8.0f * scale_);

        canvas.setColor(isActive ? theme::kBack : theme::kText);
        canvas.text(elideText(row.title, isActive ? itemBold : itemFont, nameW),
            isActive ? itemBold : itemFont, Font::kLeft, 8.0f * scale_, y, nameW, row.h);

        canvas.setColor(isActive ? theme::kBack : (isPending ? theme::kCymbals : theme::kSoft));
        canvas.text(rightText, rf, Font::kRight, rowW - rightW - 8.0f * scale_, y, rightW, row.h);
    }

    canvas.restoreState();

    // Scrollbar thumb
    if (contentHeight_ > listH && listH > 0.0f) {
        const float thumbH = std::max(28.0f * scale_, listH * (listH / contentHeight_));
        const float maxScroll = contentHeight_ - listH;
        const float thumbY = headerEnd + (listH - thumbH) * (scrollY_ / std::max(1.0f, maxScroll));
        canvas.setColor(theme::kGroove);
        canvas.roundedRectangle(w - scrollbarW, thumbY, scrollbarW * 0.75f, thumbH, 2.0f * scale_);
    }
}

} // namespace batteur::ui
