#include "Widgets.h"
#include "embedded/batteur_ui_resources.h"
#include <algorithm>
#include <cmath>

namespace batteur::ui {

using visage::Canvas;
using visage::Font;

namespace {
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kCenterSnap = 0.03f; // Of the length, on both sides
} // namespace

Font makeFont(Weight weight, float size, float scale)
{
    switch (weight) {
    case Weight::Medium:
        return Font(size, resources::InstrumentSans_Medium_ttf, scale);
    case Weight::SemiBold:
        return Font(size, resources::InstrumentSans_SemiBold_ttf, scale);
    default:
        return Font(size, resources::InstrumentSans_Regular_ttf, scale);
    }
}

float textWidth(const std::string& text, const Font& font)
{
    if (text.empty())
        return 0.0f;

    return font.stringWidth(visage::String(text).toUtf32());
}

std::string elideText(const std::string& text, const Font& font, float maxWidth)
{
    const std::u32string chars = visage::String(text).toUtf32();
    if (chars.empty() || font.stringWidth(chars) <= maxWidth)
        return text;

    if (maxWidth <= 0.0f)
        return {};

    auto prefix = [&chars](size_t count) {
        while (count > 0 && chars[count - 1] == U' ')
            --count;

        return chars.substr(0, count) + U'\u2026';
    };

    size_t lo = 0;
    size_t hi = chars.size();
    while (lo + 1 < hi) {
        const size_t mid = (lo + hi) / 2;
        if (font.stringWidth(prefix(mid)) <= maxWidth)
            lo = mid;
        else
            hi = mid;
    }
    return visage::String(prefix(lo)).toUtf8();
}

std::vector<std::string> wrapText(const std::string& text, const Font& font, float maxWidth)
{
    std::vector<std::string> lines;
    const std::u32string chars = visage::String(text).toUtf32();
    if (chars.empty())
        return lines;

    size_t start = 0;
    while (start < chars.size()) {
        // Explicit newline handling
        const size_t nl = chars.find(U'\n', start);
        const size_t segEnd = (nl == std::u32string::npos) ? chars.size() : nl;
        if (segEnd == start) {
            lines.emplace_back();
            start = segEnd + 1;
            continue;
        }
        const int fit = font.widthOverflowIndex(chars.data() + start, static_cast<int>(segEnd - start), maxWidth);
        size_t end = start + static_cast<size_t>(std::max(1, fit));
        if (end < segEnd && chars[end] != U' ') {
            const size_t space = chars.rfind(U' ', end - 1);
            if (space != std::u32string::npos && space > start)
                end = space;
        }
        lines.push_back(visage::String(chars.substr(start, end - start)).toUtf8());
        start = end;
        while (start < segEnd && chars[start] == U' ')
            ++start;

        if (start == nl)
            ++start;
    }
    return lines;
}

void paintOutlineBox(Canvas& canvas, float x, float y, float w, float h, float radius,
    uint32_t bgColor, uint32_t borderColor, float borderWidth)
{
    if ((bgColor >> 24) != 0) {
        canvas.setColor(bgColor);
        canvas.roundedRectangle(x, y, w, h, radius);
    }
    if ((borderColor >> 24) != 0 && borderWidth > 0.0f) {
        canvas.setColor(borderColor);
        canvas.roundedRectangleBorder(x, y, w, h, radius, borderWidth);
    }
}

void paintKeyCap(Canvas& canvas, const std::string& key, float rightX, float y,
    float scale, uint32_t color, float alpha)
{
    if (key.empty())
        return;

    const Font f = makeFont(Weight::Regular, 12.0f * scale, canvas.dpiScale());
    const float kw = std::max(20.0f * scale, textWidth(key, f) + 12.0f * scale);
    const float kh = 20.0f * scale;
    const float kx = rightX - kw;
    const uint32_t c = theme::withAlpha(color, alpha);
    canvas.setColor(c);
    canvas.roundedRectangleBorder(kx, y, kw, kh, 4.0f * scale, 1.0f * scale);
    canvas.text(key, f, Font::kCenter, kx, y, kw, kh);
}

// --- OutlineButton ---

OutlineButton::OutlineButton(std::string label, std::string keyCap)
    : label_(std::move(label))
    , keyCap_(std::move(keyCap))
{
    setCursorStyle(visage::MouseCursor::Pointing);
}

void OutlineButton::setLabel(std::string label)
{
    if (label_ != label) {
        label_ = std::move(label);
        redraw();
    }
}

void OutlineButton::setKeyCap(std::string keyCap)
{
    if (keyCap_ != keyCap) {
        keyCap_ = std::move(keyCap);
        redraw();
    }
}

void OutlineButton::setLight(bool show, bool active)
{
    if (showLight_ != show || lightActive_ != active) {
        showLight_ = show;
        lightActive_ = active;
        redraw();
    }
}

void OutlineButton::setPressedVisual(bool pressed)
{
    if (visualPressed_ != pressed) {
        visualPressed_ = pressed;
        redraw();
    }
}

void OutlineButton::setFontSize(float size)
{
    fontSize_ = size;
    redraw();
}

void OutlineButton::setBordered(bool bordered)
{
    bordered_ = bordered;
    redraw();
}

void OutlineButton::setTextColor(uint32_t color)
{
    textColor_ = color;
    redraw();
}

void OutlineButton::setHoverBg(uint32_t color)
{
    hoverBg_ = color;
}

void OutlineButton::setEnabled(bool enabled)
{
    if (enabled_ != enabled) {
        enabled_ = enabled;
        if (!enabled_)
            pressed_ = false;

        redraw();
    }
}

float OutlineButton::preferredWidth(bool withKeyCap) const
{
    const Font f = makeFont(Weight::SemiBold, fontSize_ * scale_);
    float w = textWidth(label_, f) + 26.0f * scale_;
    if (showLight_)
        w += 16.0f * scale_;

    if (withKeyCap) {
        const Font kf = makeFont(Weight::Regular, 12.0f * scale_);
        w += std::max(20.0f * scale_, textWidth(keyCap_, kf) + 12.0f * scale_) + 8.0f * scale_;
    }
    return w;
}

void OutlineButton::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    const float alpha = enabled_ ? 1.0f : 0.45f;
    const uint32_t bg = (enabled_ && (pressed_ || visualPressed_)) ? theme::kEdge : ((enabled_ && hovered_) ? hoverBg_ : 0x00000000u);
    const uint32_t border = bordered_ ? theme::withAlpha(theme::kEdge, alpha) : 0x00000000u;
    paintOutlineBox(canvas, 0.0f, 0.0f, w, h, 8.0f * scale_, bg, border, 1.0f * scale_);

    const Font f = makeFont(Weight::SemiBold, fontSize_ * scale_, canvas.dpiScale());
    // Nothing to keep the label away from without a border
    const float pad = bordered_ ? 12.0f * scale_ : 0.0f;
    float x = pad;
    if (showLight_) {
        const float dot = 9.0f * scale_;
        canvas.setColor(lightActive_ ? 0xffffffffu : theme::kToms);
        canvas.circle(x, (h - dot) * 0.5f, dot);
        x += dot + 7.0f * scale_;
    }

    float rightLimit = w - pad;
    if (!keyCap_.empty()) {
        paintKeyCap(canvas, keyCap_, w - 10.0f * scale_, (h - 20.0f * scale_) * 0.5f, scale_, textColor_, 0.75f * alpha);
        const Font kf = makeFont(Weight::Regular, 12.0f * scale_, canvas.dpiScale());
        rightLimit -= std::max(20.0f * scale_, textWidth(keyCap_, kf) + 12.0f * scale_) + 6.0f * scale_;
    }

    canvas.setColor(theme::withAlpha(textColor_, alpha));
    const float avail = std::max(0.0f, rightLimit - x);
    const auto align = (showLight_ || !keyCap_.empty()) ? Font::kLeft : Font::kCenter;
    canvas.text(elideText(label_, f, avail), f, align, x, 0.0f, avail, h);
}

void OutlineButton::mouseEnter(const visage::MouseEvent&)
{
    hovered_ = true;
    redraw();
}

void OutlineButton::mouseExit(const visage::MouseEvent&)
{
    hovered_ = false;
    redraw();
}

void OutlineButton::mouseDown(const visage::MouseEvent& event)
{
    if (!enabled_ || !event.isLeftButton())
        return;

    pressed_ = true;
    redraw();
    if (onPress)
        onPress(true);
}

void OutlineButton::mouseUp(const visage::MouseEvent& event)
{
    if (!enabled_ || !pressed_)
        return;

    pressed_ = false;
    redraw();
    if (onPress)
        onPress(false);

    if (onClick && event.position.x >= 0.0f && event.position.y >= 0.0f
        && event.position.x <= width() && event.position.y <= height())
        onClick();
}

// --- ResetButton ---

void ResetButton::draw(Canvas& canvas)
{
    OutlineButton::draw(canvas);

    const float size = 22.0f * scale_;
    const float unit = size / 24.0f;
    visage::Path path;
    path.moveTo(5.0f * unit, 5.0f * unit);
    path.lineTo(5.0f * unit, 10.0f * unit);
    path.lineTo(10.0f * unit, 10.0f * unit);
    path.moveTo(5.5f * unit, 10.0f * unit);
    path.arcTo(7.5f * unit, 7.5f * unit, 0.0f, true, true, visage::Point(4.5f * unit, 14.0f * unit));
    canvas.setColor(theme::withAlpha(textColor_, enabled_ ? 1.0f : 0.45f));
    canvas.stroke(path, (width() - size) * 0.5f, (height() - size) * 0.5f, size, size, 2.0f * unit);
}

// --- FeelButton ---

void FeelButton::setState(bool open, bool changed)
{
    if (open == open_ && changed == changed_)
        return;

    open_ = open;
    changed_ = changed;
    redraw();
}

void FeelButton::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    if (open_ || hovered_)
        paintOutlineBox(canvas, 0.0f, 0.0f, w, h, 6.0f * scale_, theme::kRaised, 0u, 0.0f);

    const float unit = scale_; // Of a 24 by 24 icon
    const float left = w * 0.5f - 12.0f * unit;
    const float top = h * 0.5f - 12.0f * unit;
    canvas.setColor(open_ || hovered_ ? theme::kText : theme::kSoft);
    const auto drawGear = [&](float center, float radius, float line, float teethRadius, int teeth) {
        const float x = left + center * unit;
        const float y = top + center * unit;
        const float outer = (radius + line * 0.5f) * unit;
        canvas.ring(x - outer, y - outer, 2.0f * outer, line * unit);
        const float inside = (teethRadius - line * 0.5f) * unit;
        const float outside = (teethRadius + line * 0.5f) * unit;
        const float thickness = kPi * teethRadius / static_cast<float>(teeth) * unit;
        for (int i = 0; i < teeth; ++i) {
            const float angle = 2.0f * kPi * (static_cast<float>(i) + 0.25f) / static_cast<float>(teeth);
            const float dx = std::cos(angle);
            const float dy = std::sin(angle);
            canvas.segment(x + inside * dx, y + inside * dy, x + outside * dx, y + outside * dy, thickness, false);
        }
    };
    drawGear(8.5f, 4.0f, 2.2f, 5.9f, 8);
    drawGear(17.5f, 2.3f, 1.6f, 3.7f, 6);

    if (changed_) {
        const float dot = 8.0f * scale_;
        canvas.setColor(theme::kHats);
        canvas.circle(w - dot - 2.0f * scale_, 2.0f * scale_, dot);
    }
}

// --- RangeSlider ---

RangeSlider::RangeSlider(float minVal, float maxVal, float step)
    : min_(minVal)
    , max_(maxVal)
    , step_(step)
    , value_(minVal)
{
    setCursorStyle(visage::MouseCursor::Pointing);
}

void RangeSlider::setValue(float value)
{
    const float clamped = std::clamp(value, min_, max_);
    if (clamped != value_) {
        value_ = clamped;
        redraw();
    }
}

void RangeSlider::setEnabled(bool enabled)
{
    enabled_ = enabled;
    redraw();
}

float RangeSlider::valueFromX(float x) const noexcept
{
    const float thumbR = 10.0f * scale_;
    const float usable = std::max(1.0f, width() - 2.0f * thumbR);
    const float norm = std::clamp((x - thumbR) / usable, 0.0f, 1.0f);
    float val = min_ + norm * (max_ - min_);
    if (centered_ && std::fabs(norm - 0.5f) < kCenterSnap)
        return (min_ + max_) * 0.5f;

    if (step_ > 0.0f)
        val = std::round((val - min_) / step_) * step_ + min_;

    return std::clamp(val, min_, max_);
}

void RangeSlider::change(float value)
{
    if (value != value_) {
        value_ = value;
        if (onChange)
            onChange(value_);
    }
    redraw();
}

void RangeSlider::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    const float cy = h * 0.5f;
    const float trackH = 4.0f * scale_;
    const float thumbD = 18.0f * scale_;
    const float thumbR = thumbD * 0.5f;
    const float usable = std::max(1.0f, w - thumbD);
    const float span = max_ > min_ ? (max_ - min_) : 1.0f;
    const float norm = std::clamp((value_ - min_) / span, 0.0f, 1.0f);
    const float tx = thumbR + norm * usable;
    const float alpha = enabled_ ? 1.0f : 0.45f;

    canvas.setColor(theme::withAlpha(theme::kGroove, alpha));
    canvas.roundedRectangle(0.0f, cy - trackH * 0.5f, w, trackH, trackH * 0.5f);
    if (centered_) {
        const float middle = w * 0.5f;
        const float markW = 2.0f * scale_;
        const float markH = 14.0f * scale_;
        canvas.setColor(theme::withAlpha(theme::kSoft, alpha));
        canvas.rectangle(middle - markW * 0.5f, cy - markH * 0.5f, markW, markH);
        canvas.setColor(theme::withAlpha(theme::kHats, alpha));
        canvas.rectangle(std::min(middle, tx), cy - trackH * 0.5f, std::fabs(tx - middle), trackH);
    }

    const uint32_t thumbColor = (dragging_ || hovered_) ? 0xffffffffu : theme::kText;
    canvas.setColor(theme::withAlpha(thumbColor, alpha));
    canvas.circle(tx - thumbR, cy - thumbR, thumbD);
}

void RangeSlider::mouseEnter(const visage::MouseEvent&)
{
    hovered_ = true;
    redraw();
}

void RangeSlider::mouseExit(const visage::MouseEvent&)
{
    hovered_ = false;
    redraw();
}

void RangeSlider::mouseDown(const visage::MouseEvent& event)
{
    if (!enabled_ || !event.isLeftButton())
        return;

    dragging_ = true;
    if (onBeginEdit)
        onBeginEdit();

    const bool isReset = centered_ && event.repeatClickCount() >= 2;
    change(isReset ? (min_ + max_) * 0.5f : valueFromX(event.position.x));
    if (isReset)
        mouseUp(event); // The end of the click would move it again
}

void RangeSlider::mouseDrag(const visage::MouseEvent& event)
{
    if (!dragging_)
        return;

    change(valueFromX(event.position.x));
}

void RangeSlider::mouseUp(const visage::MouseEvent&)
{
    if (!dragging_)
        return;

    dragging_ = false;
    if (onEndEdit)
        onEndEdit();

    redraw();
}

// --- ToggleButton ---

ToggleButton::ToggleButton(std::string label)
    : label_(std::move(label))
{
    setCursorStyle(visage::MouseCursor::Pointing);
}

void ToggleButton::setLabel(std::string label)
{
    label_ = std::move(label);
    redraw();
}

void ToggleButton::setChecked(bool checked)
{
    if (checked_ != checked) {
        checked_ = checked;
        redraw();
    }
}

void ToggleButton::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    const float pillW = 36.0f * scale_;
    const float pillH = 20.0f * scale_;
    const float knobD = 14.0f * scale_;
    const float pillX = w - pillW;
    const float pillY = (h - pillH) * 0.5f;

    const Font f = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
    canvas.setColor(hovered_ ? theme::kText : theme::kSoft);
    canvas.text(elideText(label_, f, std::max(0.0f, pillX - 10.0f * scale_)), f, Font::kLeft, 0.0f, 0.0f, std::max(0.0f, pillX - 10.0f * scale_), h);

    canvas.setColor(checked_ ? theme::kToms : theme::kGroove);
    canvas.roundedRectangle(pillX, pillY, pillW, pillH, pillH * 0.5f);

    const float knobX = checked_ ? (pillX + pillW - knobD - 3.0f * scale_) : (pillX + 3.0f * scale_);
    canvas.setColor(checked_ ? theme::kBack : theme::kText);
    canvas.circle(knobX, pillY + (pillH - knobD) * 0.5f, knobD);
}

void ToggleButton::mouseEnter(const visage::MouseEvent&)
{
    hovered_ = true;
    redraw();
}

void ToggleButton::mouseExit(const visage::MouseEvent&)
{
    hovered_ = false;
    redraw();
}

void ToggleButton::mouseDown(const visage::MouseEvent& event)
{
    if (!event.isLeftButton())
        return;

    checked_ = !checked_;
    if (onToggle)
        onToggle(checked_);

    redraw();
}

// --- SelectBox ---

void SelectBox::setLabel(std::string label)
{
    if (label_ != label) {
        label_ = std::move(label);
        redraw();
    }
}

void SelectBox::setOptions(std::vector<Option> options)
{
    options_ = std::move(options);
    redraw();
}

void SelectBox::setSelectedId(const std::string& id)
{
    if (selectedId_ != id) {
        selectedId_ = id;
        for (const auto& opt : options_) {
            if (opt.id == id) {
                label_ = opt.label;
                break;
            }
        }
        redraw();
    }
}

void SelectBox::draw(Canvas& canvas)
{
    const float w = width();
    const float h = height();
    paintOutlineBox(canvas, 0.0f, 0.0f, w, h, 8.0f * scale_,
        hovered_ ? theme::kRaised : theme::kBack, theme::kEdge, 1.0f * scale_);

    const Font f = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
    const float pad = 10.0f * scale_;
    const float textW = std::max(0.0f, w - pad * 2.0f - 16.0f * scale_);
    canvas.setColor(theme::kText);
    canvas.text(elideText(label_, f, textW), f, Font::kLeft, pad, 0.0f, textW, h);

    // Chevron down
    const float cx = w - 15.0f * scale_;
    const float cy = h * 0.5f;
    canvas.setColor(theme::kSoft);
    canvas.segment(cx - 4.0f * scale_, cy - 2.0f * scale_, cx, cy + 2.5f * scale_, 1.5f * scale_, true);
    canvas.segment(cx, cy + 2.5f * scale_, cx + 4.0f * scale_, cy - 2.0f * scale_, 1.5f * scale_, true);
}

void SelectBox::mouseEnter(const visage::MouseEvent&)
{
    hovered_ = true;
    redraw();
}

void SelectBox::mouseExit(const visage::MouseEvent&)
{
    hovered_ = false;
    redraw();
}

void SelectBox::openMenuIn(ModalOverlay& overlay, std::function<void(const std::string&)> onPick)
{
    const auto p = positionInWindow();
    overlay.showMenu(options_, selectedId_, p.x, p.y + height() + 4.0f * scale_, width(), std::move(onPick));
}

void SelectBox::mouseDown(const visage::MouseEvent& event)
{
    if (!event.isLeftButton())
        return;

    if (onOpenMenu)
        onOpenMenu(*this, options_);
}

// --- Popup Menu ---

namespace {

    class MenuPopup final : public visage::Frame {
    public:
        MenuPopup(std::vector<SelectBox::Option> items, std::string selectedId,
            float scale, std::function<void(const std::string&)> onPick)
            : items_(std::move(items))
            , selectedId_(std::move(selectedId))
            , scale_(scale)
            , onPick_(std::move(onPick))
        {
            setCursorStyle(visage::MouseCursor::Pointing);
        }

        static float itemHeight(float scale) { return 30.0f * scale; }
        static float heightFor(size_t count, float scale)
        {
            return std::min(280.0f * scale, static_cast<float>(std::max<size_t>(1, count)) * itemHeight(scale) + 8.0f * scale);
        }

    protected:
        void draw(Canvas& canvas) override
        {
            const float w = width();
            const float h = height();
            paintOutlineBox(canvas, 0.0f, 0.0f, w, h, 8.0f * scale_, theme::kBack, theme::kEdge, 1.0f * scale_);

            const Font f = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
            const float rowH = itemHeight(scale_);
            float y = 4.0f * scale_ - scroll_;
            for (size_t i = 0; i < items_.size(); ++i) {
                if (y + rowH >= 0.0f && y <= h) {
                    const bool selected = (items_[i].id == selectedId_);
                    const bool hovered = (static_cast<int>(i) == hovered_);
                    if (selected) {
                        canvas.setColor(theme::kRaised);
                        canvas.roundedRectangle(4.0f * scale_, y, w - 8.0f * scale_, rowH, 5.0f * scale_);
                    } else if (hovered) {
                        canvas.setColor(theme::kBand);
                        canvas.roundedRectangle(4.0f * scale_, y, w - 8.0f * scale_, rowH, 5.0f * scale_);
                    }
                    canvas.setColor(selected ? theme::kText : theme::kSoft);
                    canvas.text(elideText(items_[i].label, f, w - 24.0f * scale_), f, Font::kLeft,
                        12.0f * scale_, y, w - 24.0f * scale_, rowH);
                }
                y += rowH;
            }
        }

        void mouseMove(const visage::MouseEvent& event) override
        {
            const int idx = indexAt(event.position.y);
            if (idx != hovered_) {
                hovered_ = idx;
                redraw();
            }
        }

        void mouseDown(const visage::MouseEvent& event) override
        {
            if (!event.isLeftButton())
                return;

            const int idx = indexAt(event.position.y);
            if (idx >= 0 && static_cast<size_t>(idx) < items_.size() && onPick_)
                onPick_(items_[static_cast<size_t>(idx)].id);
        }

        bool mouseWheel(const visage::MouseEvent& event) override
        {
            const float contentH = static_cast<float>(items_.size()) * itemHeight(scale_) + 8.0f * scale_;
            const float maxScroll = std::max(0.0f, contentH - height());
            scroll_ = std::clamp(scroll_ - event.wheel_delta_y * 24.0f * scale_, 0.0f, maxScroll);
            redraw();
            return true;
        }

    private:
        int indexAt(float y) const noexcept
        {
            const int idx = static_cast<int>((y + scroll_ - 4.0f * scale_) / itemHeight(scale_));
            return (idx >= 0 && static_cast<size_t>(idx) < items_.size()) ? idx : -1;
        }

        std::vector<SelectBox::Option> items_;
        std::string selectedId_;
        float scale_ = 1.0f;
        int hovered_ = -1;
        float scroll_ = 0.0f;
        std::function<void(const std::string&)> onPick_;
    };

} // namespace

// --- ModalOverlay ---

ModalOverlay::ModalOverlay()
{
    setOnTop(true);
    setAcceptsKeystrokes(true);
    menuBackdrop_.onClick = [this] { closeMenu(); };
    addChild(menuBackdrop_, false);
}

void ModalOverlay::showDialog(std::unique_ptr<DialogFrame> dialog, float dialogW, float dialogH)
{
    closeMenu();
    if (dialog_) {
        dialog_->onDismiss();
        removeChild(*dialog_);
        retired_.push_back(std::move(dialog_));
    }
    dialogW_ = dialogW;
    dialogH_ = dialogH;
    dialog_ = std::move(dialog);
    if (dialog_)
        addChild(*dialog_);

    layoutContent();
    updateVisibility();
    if (dialog_)
        requestKeyboardFocus();

    redraw();
}

void ModalOverlay::showMenu(const std::vector<SelectBox::Option>& items, const std::string& selectedId,
    float x, float y, float width, std::function<void(const std::string&)> onPick)
{
    closeMenu();
    menuX_ = x;
    menuY_ = y;
    menuW_ = width;
    menuH_ = MenuPopup::heightFor(items.size(), scale_);
    menu_ = std::make_unique<MenuPopup>(items, selectedId, scale_, [this, cb = std::move(onPick)](const std::string& id) {
        auto picked = cb;
        closeMenu();
        if (picked)
            picked(id);
    });
    // Ensure menuBackdrop_ and menu_ sit above dialog_.
    removeChild(menuBackdrop_);
    addChild(menuBackdrop_, true);
    addChild(*menu_, true);
    layoutContent();
    updateVisibility();
    requestKeyboardFocus();
    redraw();
}

void ModalOverlay::closeMenu()
{
    if (!menu_)
        return;

    const bool hadDialog = (dialog_ != nullptr);
    removeChild(*menu_);
    retired_.push_back(std::move(menu_));
    menuBackdrop_.setVisible(false);
    updateVisibility();
    if (!hadDialog && onClosed)
        onClosed();

    redraw();
}

void ModalOverlay::closeDialog()
{
    closeMenu();
    if (!dialog_)
        return;

    dialog_->onDismiss();
    removeChild(*dialog_);
    retired_.push_back(std::move(dialog_));
    updateVisibility();
    if (onClosed)
        onClosed();

    redraw();
}

void ModalOverlay::close()
{
    if (dialog_)
        closeDialog();
    else if (menu_)
        closeMenu();
}

void ModalOverlay::refreshDialog()
{
    if (dialog_)
        dialog_->refresh();
}

void ModalOverlay::flushRetired()
{
    retired_.clear();
}

void ModalOverlay::updateVisibility()
{
    setVisible(dialog_ != nullptr || menu_ != nullptr);
}

void ModalOverlay::layoutContent()
{
    const float maxW = std::max(100.0f, width() - 32.0f * scale_);
    const float maxH = std::max(100.0f, height() - 32.0f * scale_);
    if (dialog_) {
        const float cw = std::min(dialogW_, maxW);
        const float ch = std::min(dialogH_, maxH);
        dialog_->setBounds(std::round((width() - cw) * 0.5f), std::round((height() - ch) * 0.5f), cw, ch);
    }
    menuBackdrop_.setBounds(0.0f, 0.0f, width(), height());
    if (menu_) {
        const float cw = std::min(menuW_, maxW);
        const float ch = std::min(menuH_, maxH);
        const float x = std::clamp(menuX_, 8.0f * scale_, std::max(8.0f * scale_, width() - cw - 8.0f * scale_));
        float y = menuY_;
        if (y + ch > height() - 8.0f * scale_)
            y = std::max(8.0f * scale_, menuY_ - ch - 38.0f * scale_);

        menu_->setBounds(x, y, cw, ch);
    }
}

void ModalOverlay::resized()
{
    layoutContent();
}

void ModalOverlay::draw(Canvas& canvas)
{
    if (dialog_) {
        canvas.setColor(theme::kBackdrop);
        canvas.fill(0.0f, 0.0f, width(), height());
    }
}

void ModalOverlay::mouseDown(const visage::MouseEvent&)
{
    close();
}

bool ModalOverlay::keyPress(const visage::KeyEvent& event)
{
    if (event.keyCode() == visage::KeyCode::Escape) {
        if (menu_)
            closeMenu();
        else if (dialog_)
            closeDialog();

        return true;
    }
    return false;
}

// --- DialogFrame ---

DialogFrame::DialogFrame(std::string title)
    : title_(std::move(title))
    , closeButton_("Close")
{
    addChild(closeButton_);
    closeButton_.onClick = [this] {
        if (onClose_)
            onClose_();
    };
}

void DialogFrame::setScale(float scale)
{
    scale_ = scale;
    closeButton_.setScale(scale);
    resized();
    redraw();
}

float DialogFrame::preferredHeight(float, float) const
{
    return 0.0f;
}

void DialogFrame::draw(Canvas& canvas)
{
    paintOutlineBox(canvas, 0.0f, 0.0f, width(), height(), 12.0f * scale_, theme::kBack, theme::kEdge, 1.0f * scale_);
    const Font tf = makeFont(Weight::SemiBold, 20.0f * scale_, canvas.dpiScale());
    canvas.setColor(theme::kText);
    canvas.text(title_, tf, Font::kLeft, 24.0f * scale_, 20.0f * scale_, width() - 48.0f * scale_, 30.0f * scale_);
}

void DialogFrame::resized()
{
    const float btnW = 86.0f * scale_;
    const float btnH = 38.0f * scale_;
    closeButton_.setBounds(24.0f * scale_, height() - btnH - 20.0f * scale_, btnW, btnH);
}

} // namespace batteur::ui
