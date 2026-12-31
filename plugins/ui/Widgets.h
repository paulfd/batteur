#pragma once

#include "EditorHost.h"
#include "StandaloneSettings.h"
#include "Theme.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <visage/graphics.h>
#include <visage/ui.h>
#include <visage/widgets.h>

namespace batteur::ui {

enum class Weight {
    Regular,
    Medium,
    SemiBold,
};

visage::Font makeFont(Weight weight, float size, float scale = 1.0f);
float textWidth(const std::string& text, const visage::Font& font);
std::string elideText(const std::string& text, const visage::Font& font, float maxWidth);
std::vector<std::string> wrapText(const std::string& text, const visage::Font& font, float maxWidth);

void paintOutlineBox(visage::Canvas& canvas, float x, float y, float w, float h, float radius,
    uint32_t bgColor, uint32_t borderColor, float borderWidth = 1.0f);
void paintKeyCap(visage::Canvas& canvas, const std::string& key, float rightX, float y,
    float scale, uint32_t color, float alpha = 0.75f);

class OutlineButton : public visage::Frame {
public:
    OutlineButton(std::string label = {}, std::string keyCap = {});

    void setLabel(std::string label);
    void setKeyCap(std::string keyCap);
    void setLight(bool show, bool active = false);
    void setPressedVisual(bool pressed);
    void setFontSize(float size);
    void setBordered(bool bordered);
    void setTextColor(uint32_t color);
    void setHoverBg(uint32_t color);
    void setEnabled(bool enabled);
    void setScale(float scale) { scale_ = scale; }
    float preferredWidth() const { return preferredWidth(!keyCap_.empty()); }
    float preferredWidth(bool withKeyCap) const;

    std::function<void()> onClick;
    std::function<void(bool down)> onPress;

protected:
    void draw(visage::Canvas& canvas) override;
    void mouseEnter(const visage::MouseEvent&) override;
    void mouseExit(const visage::MouseEvent&) override;
    void mouseDown(const visage::MouseEvent& event) override;
    void mouseUp(const visage::MouseEvent& event) override;

    std::string label_;
    std::string keyCap_;
    float fontSize_ = 14.0f;
    float scale_ = 1.0f;
    bool bordered_ = true;
    bool enabled_ = true;
    bool showLight_ = false;
    bool lightActive_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    bool visualPressed_ = false;
    uint32_t textColor_ = theme::kText;
    uint32_t hoverBg_ = theme::kRaised;
};

/// The arrow of web/site/index.html, which the font does not have
class ResetButton final : public OutlineButton {
protected:
    void draw(visage::Canvas& canvas) override;
};

/// The double gear of web/site/index.html. It opens the feel, and tells when it is not as written.
class FeelButton final : public OutlineButton {
public:
    void setState(bool open, bool changed);

protected:
    void draw(visage::Canvas& canvas) override;

private:
    bool open_ = false;
    bool changed_ = false;
};

class RangeSlider : public visage::Frame {
public:
    RangeSlider(float minVal = 0.0f, float maxVal = 1.0f, float step = 0.0f);

    void setValue(float value);
    float value() const noexcept { return value_; }
    void setScale(float scale) { scale_ = scale; }
    void setEnabled(bool enabled);
    /// The middle is the neutral value: easy to find again, also with a double click
    void setCentered(bool centered) { centered_ = centered; }

    std::function<void()> onBeginEdit;
    std::function<void(float)> onChange;
    std::function<void()> onEndEdit;

protected:
    void draw(visage::Canvas& canvas) override;
    void mouseEnter(const visage::MouseEvent&) override;
    void mouseExit(const visage::MouseEvent&) override;
    void mouseDown(const visage::MouseEvent& event) override;
    void mouseDrag(const visage::MouseEvent& event) override;
    void mouseUp(const visage::MouseEvent& event) override;

private:
    float valueFromX(float x) const noexcept;
    void change(float value);

    float min_ = 0.0f;
    float max_ = 1.0f;
    float step_ = 0.0f;
    float value_ = 0.0f;
    float scale_ = 1.0f;
    bool centered_ = false;
    bool enabled_ = true;
    bool hovered_ = false;
    bool dragging_ = false;
};

class ToggleButton : public visage::Frame {
public:
    explicit ToggleButton(std::string label = {});

    void setLabel(std::string label);
    void setChecked(bool checked);
    bool checked() const noexcept { return checked_; }
    void setScale(float scale) { scale_ = scale; }

    std::function<void(bool)> onToggle;

protected:
    void draw(visage::Canvas& canvas) override;
    void mouseEnter(const visage::MouseEvent&) override;
    void mouseExit(const visage::MouseEvent&) override;
    void mouseDown(const visage::MouseEvent& event) override;

private:
    std::string label_;
    bool checked_ = false;
    bool hovered_ = false;
    float scale_ = 1.0f;
};

class ModalOverlay;

class SelectBox : public visage::Frame {
public:
    struct Option {
        std::string id;
        std::string label;
    };

    SelectBox() = default;

    void setLabel(std::string label);
    void setOptions(std::vector<Option> options);
    void setSelectedId(const std::string& id);
    const std::string& selectedId() const noexcept { return selectedId_; }
    void setScale(float scale) { scale_ = scale; }
    void openMenuIn(ModalOverlay& overlay, std::function<void(const std::string&)> onPick);

    std::function<void(SelectBox&, const std::vector<Option>&)> onOpenMenu;

protected:
    void draw(visage::Canvas& canvas) override;
    void mouseEnter(const visage::MouseEvent&) override;
    void mouseExit(const visage::MouseEvent&) override;
    void mouseDown(const visage::MouseEvent& event) override;

private:
    std::string label_;
    std::vector<Option> options_;
    std::string selectedId_;
    bool hovered_ = false;
    float scale_ = 1.0f;
};

class DialogFrame : public visage::Frame {
public:
    explicit DialogFrame(std::string title);

    void setScale(float scale);
    void setOnClose(std::function<void()> cb) { onClose_ = std::move(cb); }
    virtual void refresh() { }
    /// Height that shows all the content at this width, or 0 when it does not depend on the content
    virtual float preferredHeight(float width, float dpiScale) const;
    virtual void onDismiss() { }

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;
    void mouseDown(const visage::MouseEvent&) override { } // consume clicks inside dialog
    float footerHeight() const noexcept { return 76.0f * scale_; } // Close button and the margins around it

    std::string title_;
    float scale_ = 1.0f;
    OutlineButton closeButton_;
    std::function<void()> onClose_;
};

class ModalOverlay : public visage::Frame {
public:
    ModalOverlay();

    void showDialog(std::unique_ptr<DialogFrame> dialog, float dialogW, float dialogH);
    void showMenu(const std::vector<SelectBox::Option>& items, const std::string& selectedId,
        float x, float y, float width, std::function<void(const std::string&)> onPick);
    void closeMenu();
    void closeDialog();
    void close();
    void refreshDialog();
    void flushRetired();
    bool isOpen() const noexcept { return dialog_ != nullptr || menu_ != nullptr; }
    void setScale(float scale) { scale_ = scale; }

    std::function<void()> onClosed;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;
    void mouseDown(const visage::MouseEvent& event) override;
    bool keyPress(const visage::KeyEvent& event) override;

private:
    class MenuBackdrop final : public visage::Frame {
    public:
        std::function<void()> onClick;

    protected:
        void mouseDown(const visage::MouseEvent&) override
        {
            if (onClick)
                onClick();
        }
    };

    void layoutContent();
    void updateVisibility();

    std::unique_ptr<DialogFrame> dialog_;
    MenuBackdrop menuBackdrop_;
    std::unique_ptr<visage::Frame> menu_;
    std::vector<std::unique_ptr<visage::Frame>> retired_;
    float dialogW_ = 0.0f;
    float dialogH_ = 0.0f;
    float menuX_ = 0.0f;
    float menuY_ = 0.0f;
    float menuW_ = 0.0f;
    float menuH_ = 0.0f;
    float scale_ = 1.0f;
};

} // namespace batteur::ui
