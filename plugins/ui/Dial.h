#pragma once

#include "DialModel.h"
#include "Widgets.h"
#include <array>
#include <functional>
#include <string>
#include <visage/ui.h>

namespace batteur::ui {

class DialFrame : public visage::Frame {
public:
    DialFrame();

    void setScale(float scale);
    void setBeat(int timeNum, int timeDenom, std::vector<DialMark> preview);
    void setBarDuration(double seconds);
    void setState(float position, bool playing, double nowSec);
    void addHit(uint8_t note, float velocity, float barPosition, double nowSec);
    void setCenterText(std::string status, std::string subtext);
    void tick(double nowSec);

    bool shouldAnimate() const noexcept { return model_.shouldAnimate(); }

    std::function<void()> onStop;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;

private:
    void measureLabels(float radiusScale, float dpiScale);
    void drawHit(visage::Canvas& canvas, float cx, float cy, float R,
        const DialMark& mark, float opacity, float flash);

    DialModel model_;
    std::array<LabelSpan, 5> labelSpans_ {};
    std::array<std::vector<float>, 5> letterWidths_ {};
    float labelFontSize_ = 0.06f;
    float measuredR_ = 0.0f;
    float scale_ = 1.0f;
    double nowSec_ = 0.0;
    std::string statusText_ = "Ready";
    std::string subtext_;
    OutlineButton stopButton_;
};

} // namespace batteur::ui
